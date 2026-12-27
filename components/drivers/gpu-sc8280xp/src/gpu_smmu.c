/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * SC8280XP Adreno SMMU-500 setup.
 *
 * CB1 maps the GMU firmware windows (StreamID 5, fixed IOVAs at 0x4000 and
 * 0x60000000..0x60400000) with 4KB LPAE pages.  CB0 identity-maps [0, 64GB)
 * for GPU StreamIDs 0/1 with 1GB blocks, which covers all DMA BOs and keeps
 * GPU virtual addresses equal to physical addresses.
 */

#include "gpu_internal.h"

#include <string.h>

#define ADRENO_SMMU_OFF 0x000a0000u

#define SMMU_GR0_ID0 0x00000020u
#define SMMU_GR0_ID1 0x00000024u
#define SMMU_GR0_ID2 0x00000028u
#define SMMU_GR0_sCR0 0x00000000u
#define SMMU_sCR0_CLIENTPD (1u << 0)
#define SMMU_sCR0_USFCFG (1u << 10)
#define SMMU_GR0_SMR(n) (0x00000800u + ((n) << 2))
#define SMMU_GR0_S2CR(n) (0x00000c00u + ((n) << 2))
#define SMMU_SMR_VALID (1u << 31)
#define SMMU_SMR_SID_MASK (0xc00u << 16)
#define SMMU_S2CR_TRANS 0u
#define SMMU_GMU_SID 5u
#define SMMU_GMU_SMR 2u

#define SMMU_GR1_CBAR(n) (0x00000000u + ((n) << 2))
#define SMMU_GR1_CBA2R(n) (0x00000800u + ((n) << 2))
#define SMMU_CBAR_STAGE1 ((1u << 16) | (0xfu << 12) | (3u << 8))
#define SMMU_CBA2R_VA64 (1u << 0)

#define SMMU_CB_SCTLR 0x00000000u
#define SMMU_CB_ACTLR 0x00000004u
#define SMMU_CB_TCR2 0x00000010u
#define SMMU_CB_TTBR0 0x00000020u
#define SMMU_CB_TTBR1 0x00000028u
#define SMMU_CB_TCR 0x00000030u
#define SMMU_CB_S1_MAIR0 0x00000038u
#define SMMU_CB_S1_MAIR1 0x0000003cu
#define SMMU_CB_FSR 0x00000058u
#define SMMU_CB_S1_TLBIASID 0x00000610u
#define SMMU_CB_TLBSYNC 0x000007f0u
#define SMMU_CB_TLBSTATUS 0x000007f4u
#define SMMU_CB_TLBSTATUS_ACTIVE (1u << 0)
#define SMMU_SCTLR_STAGE1 \
    ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 5) | (1u << 8) | (1u << 12))
#define SMMU_ACTLR_ADRENO 0x00000303u
#define SMMU_TCR_EPD1 (1u << 23)
#define SMMU_TCR_SH0_OS (2u << 12)
#define SMMU_TCR_T0SZ 25u
#define SMMU_TCR2_STAGE1 ((7u << 15) | (1u << 4) | (1u << 0))
#define LPAE_ASID 1u
#define LPAE_MAIR0 0xf404ff44u

#define LPAE_ADDR_MASK (((1ULL << 48) - 1ULL) & ~0xfffULL)
#define LPAE_TYPE_TABLE 3ULL
#define LPAE_TYPE_BLOCK 1ULL
#define LPAE_AF (1ULL << 10)
#define LPAE_SH_OS (2ULL << 8)
#define LPAE_AP_UNPRIV (1ULL << 6)
#define LPAE_nG (1ULL << 11)
#define LPAE_PROT_PRIV (LPAE_AF | LPAE_nG | LPAE_SH_OS)
#define LPAE_PROT_UNPRIV (LPAE_PROT_PRIV | LPAE_AP_UNPRIV)
#define LPAE_IDENTITY_GB 64u
#define SMMU_PT_POOL_SIZE (64u * 1024u)

static gpu_dma_buf_t g_pt_pool;
static gpu_dma_buf_t g_cb0_pt;
static uint32_t g_pt_used;
static bool g_cb1_ready;
static bool g_cb0_ready;

static inline uintptr_t smmu_reg(uint32_t offset) {
    return gpu_mmio_base() + ADRENO_SMMU_OFF + offset;
}

static inline uint32_t smmu_rd(uint32_t offset) {
    return gpu_mmio_read(smmu_reg(offset));
}

static inline void smmu_wr(uint32_t offset, uint32_t value) {
    gpu_mmio_write(smmu_reg(offset), value);
}

static uint64_t *pt_alloc_page(void) {
    if (!g_pt_pool.va || g_pt_used + 4096u > g_pt_pool.size) {
        return 0;
    }
    uint64_t *page = (uint64_t *)(g_pt_pool.va + g_pt_used);
    memset(page, 0, 4096u);
    g_pt_used += 4096u;
    return page;
}

static uint64_t pt_pa_of(const void *ptr) {
    return g_pt_pool.pa +
           (uint64_t)((uintptr_t)ptr - (uintptr_t)g_pt_pool.va);
}

static uint64_t *pt_va_of(uint64_t pa) {
    if (pa < g_pt_pool.pa || pa >= g_pt_pool.pa + g_pt_pool.size) {
        return 0;
    }
    return (uint64_t *)(uintptr_t)((uintptr_t)g_pt_pool.va +
                                   (uintptr_t)(pa - g_pt_pool.pa));
}

static int lpae_map_range(uint64_t iova, uint64_t pa, uint32_t size,
                          uint64_t prot) {
    uint64_t *l1 = (uint64_t *)g_pt_pool.va;
    if (!l1 || (iova & 0xfffULL) || (pa & 0xfffULL) || (size & 0xfffU)) {
        return -1;
    }
    for (uint32_t off = 0; off < size; off += 4096u) {
        uint64_t va = iova + off;
        uint64_t phys = pa + off;
        uint32_t i1 = (uint32_t)((va >> 30) & 0x1ffu);
        uint32_t i2 = (uint32_t)((va >> 21) & 0x1ffu);
        uint32_t i3 = (uint32_t)((va >> 12) & 0x1ffu);

        uint64_t *l2;
        if (!(l1[i1] & 1ULL)) {
            l2 = pt_alloc_page();
            if (!l2) {
                return -2;
            }
            l1[i1] = (pt_pa_of(l2) & LPAE_ADDR_MASK) | LPAE_TYPE_TABLE;
        } else {
            l2 = pt_va_of(l1[i1] & LPAE_ADDR_MASK);
            if (!l2) {
                return -3;
            }
        }
        uint64_t *l3;
        if (!(l2[i2] & 1ULL)) {
            l3 = pt_alloc_page();
            if (!l3) {
                return -4;
            }
            l2[i2] = (pt_pa_of(l3) & LPAE_ADDR_MASK) | LPAE_TYPE_TABLE;
        } else {
            l3 = pt_va_of(l2[i2] & LPAE_ADDR_MASK);
            if (!l3) {
                return -5;
            }
        }
        l3[i3] = (phys & LPAE_ADDR_MASK) | prot | LPAE_TYPE_TABLE;
    }
    return 0;
}

static int smmu_program_context(uint32_t gr1_off, uint32_t cb_off,
                                uint32_t cbndx, uint64_t root_pa,
                                const char *name) {
    smmu_wr(cb_off + SMMU_CB_SCTLR, 0);
    smmu_wr(cb_off + SMMU_CB_ACTLR, SMMU_ACTLR_ADRENO);
    smmu_wr(gr1_off + SMMU_GR1_CBA2R(cbndx), SMMU_CBA2R_VA64);
    smmu_wr(gr1_off + SMMU_GR1_CBAR(cbndx), SMMU_CBAR_STAGE1);
    smmu_wr(cb_off + SMMU_CB_TCR2, SMMU_TCR2_STAGE1);
    smmu_wr(cb_off + SMMU_CB_TCR,
            SMMU_TCR_EPD1 | SMMU_TCR_SH0_OS | SMMU_TCR_T0SZ);
    uint64_t ttbr0 = (root_pa & LPAE_ADDR_MASK) |
                     ((uint64_t)LPAE_ASID << 48);
    uint64_t ttbr1 = (uint64_t)LPAE_ASID << 48;
    smmu_wr(cb_off + SMMU_CB_TTBR0, (uint32_t)ttbr0);
    smmu_wr(cb_off + SMMU_CB_TTBR0 + 4, (uint32_t)(ttbr0 >> 32));
    smmu_wr(cb_off + SMMU_CB_TTBR1, (uint32_t)ttbr1);
    smmu_wr(cb_off + SMMU_CB_TTBR1 + 4, (uint32_t)(ttbr1 >> 32));
    smmu_wr(cb_off + SMMU_CB_S1_MAIR0, LPAE_MAIR0);
    smmu_wr(cb_off + SMMU_CB_S1_MAIR1, 0);
    gpu_dmb();

    smmu_wr(cb_off + SMMU_CB_S1_TLBIASID, LPAE_ASID);
    smmu_wr(cb_off + SMMU_CB_TLBSYNC, 0);
    for (unsigned i = 0; i < 100000; i++) {
        if (!(smmu_rd(cb_off + SMMU_CB_TLBSTATUS) &
              SMMU_CB_TLBSTATUS_ACTIVE)) {
            break;
        }
        gpu_delay_us(1);
    }
    if (smmu_rd(cb_off + SMMU_CB_TLBSTATUS) & SMMU_CB_TLBSTATUS_ACTIVE) {
        gpu_log("smmu %s tlb sync timeout\n", name);
        return -1;
    }
    smmu_wr(cb_off + SMMU_CB_FSR, smmu_rd(cb_off + SMMU_CB_FSR));
    smmu_wr(cb_off + SMMU_CB_SCTLR, SMMU_SCTLR_STAGE1);
    gpu_dmb();
    gpu_log("smmu %s ready ttbr0=0x%llx cb=0x%x sctlr=0x%08x\n", name,
            (unsigned long long)ttbr0, cb_off,
            smmu_rd(cb_off + SMMU_CB_SCTLR));
    return 0;
}

int gpu_smmu_init(const gpu_dma_buf_t *gmu_icache,
                  const gpu_dma_buf_t *gmu_dummy,
                  const gpu_dma_buf_t *gmu_debug,
                  const gpu_dma_buf_t *gmu_log,
                  const gpu_dma_buf_t *gmu_hfi) {
    if (g_cb1_ready && g_cb0_ready) {
        return 0;
    }
    if (!gmu_icache || !gmu_dummy || !gmu_debug || !gmu_log || !gmu_hfi ||
        !gmu_icache->va || !gmu_dummy->va || !gmu_debug->va ||
        !gmu_log->va || !gmu_hfi->va) {
        gpu_log("smmu buffers missing\n");
        return -1;
    }
    uint32_t id0 = smmu_rd(SMMU_GR0_ID0);
    uint32_t id1 = smmu_rd(SMMU_GR0_ID1);
    uint32_t id2 = smmu_rd(SMMU_GR0_ID2);
    uint32_t pgshift = (id1 & (1u << 31)) ? 16u : 12u;
    uint32_t numpage = 1u << (((id1 >> 28) & 0x7u) + 1u);
    uint32_t numcb = id1 & 0xffu;
    gpu_log("smmu id=%08x/%08x/%08x pgshift=%u pages=%u cb=%u\n",
            id0, id1, id2, pgshift, numpage, numcb);
    if (pgshift != 12u || numpage != 16u || numcb < 2u ||
        (id2 & 0xffu) != 0x11u) {
        gpu_log("smmu geometry unsupported\n");
        return -1;
    }
    uint32_t page_size = 1u << pgshift;
    uint32_t gr1_off = page_size;
    uint32_t cb0_off = numpage * page_size;
    uint32_t cb1_off = (numpage + 1u) * page_size;

    if (!g_pt_pool.va &&
        gpu_dma_alloc(&g_pt_pool, SMMU_PT_POOL_SIZE, "smmu-pt") != 0) {
        return -1;
    }
    if (!g_cb0_pt.va &&
        gpu_dma_alloc(&g_cb0_pt, 4096u, "smmu-cb0") != 0) {
        return -1;
    }

    if (!g_cb1_ready) {
        g_pt_used = 4096u;
        memset(g_pt_pool.va, 0, g_pt_pool.size);
        if (lpae_map_range(ADRENO_GMU_ICACHE_IOVA, gmu_icache->pa,
                           gmu_icache->size, LPAE_PROT_PRIV) != 0 ||
            lpae_map_range(ADRENO_GMU_DUMMY_IOVA, gmu_dummy->pa,
                           gmu_dummy->size, LPAE_PROT_PRIV) != 0 ||
            lpae_map_range(ADRENO_GMU_DEBUG_IOVA, gmu_debug->pa,
                           gmu_debug->size, LPAE_PROT_PRIV) != 0 ||
            lpae_map_range(ADRENO_GMU_LOG_IOVA, gmu_log->pa,
                           gmu_log->size, LPAE_PROT_UNPRIV) != 0 ||
            lpae_map_range(ADRENO_GMU_HFI_IOVA, gmu_hfi->pa,
                           gmu_hfi->size, LPAE_PROT_UNPRIV) != 0) {
            gpu_log("smmu cb1 page table build failed\n");
            return -1;
        }
        gpu_dmb();
        smmu_wr(SMMU_GR0_SMR(SMMU_GMU_SMR),
                SMMU_SMR_VALID | SMMU_SMR_SID_MASK | SMMU_GMU_SID);
        smmu_wr(SMMU_GR0_S2CR(SMMU_GMU_SMR), SMMU_S2CR_TRANS | 1u);
        if (smmu_program_context(gr1_off, cb1_off, 1, g_pt_pool.pa,
                                 "cb1") != 0) {
            return -1;
        }
        gpu_log("smmu cb1 pages=%u smr2=0x%08x s2cr2=0x%08x\n",
                g_pt_used / 4096u, smmu_rd(SMMU_GR0_SMR(SMMU_GMU_SMR)),
                smmu_rd(SMMU_GR0_S2CR(SMMU_GMU_SMR)));
        g_cb1_ready = true;
    }

    if (!g_cb0_ready) {
        uint64_t *l1 = (uint64_t *)g_cb0_pt.va;
        memset(l1, 0, 4096u);
        for (uint32_t i = 0; i < LPAE_IDENTITY_GB; i++) {
            uint64_t pa = (uint64_t)i << 30;
            l1[i] = (pa & LPAE_ADDR_MASK) | LPAE_PROT_UNPRIV |
                    LPAE_TYPE_BLOCK;
        }
        gpu_dmb();
        smmu_wr(SMMU_GR0_SMR(0),
                SMMU_SMR_VALID | SMMU_SMR_SID_MASK | 0u);
        smmu_wr(SMMU_GR0_S2CR(0), SMMU_S2CR_TRANS | 0u);
        smmu_wr(SMMU_GR0_SMR(1),
                SMMU_SMR_VALID | SMMU_SMR_SID_MASK | 1u);
        smmu_wr(SMMU_GR0_S2CR(1), SMMU_S2CR_TRANS | 0u);
        if (smmu_program_context(gr1_off, cb0_off, 0, g_cb0_pt.pa,
                                 "cb0") != 0) {
            return -1;
        }
        g_cb0_ready = true;
    }

    uint32_t scr0 = smmu_rd(SMMU_GR0_sCR0);
    scr0 &= ~(SMMU_sCR0_CLIENTPD | (1u << 1) | (1u << 2) | (1u << 4) |
              (1u << 5));
    scr0 |= SMMU_sCR0_USFCFG;
    smmu_wr(SMMU_GR0_sCR0, scr0);
    gpu_dmb();
    return 0;
}
