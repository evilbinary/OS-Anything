/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * APPS SMMU stage-1 context for the VFE3 RDI write master (SID 0x2060,
 * SMR mask 0x4e0) mapping one packed RAW10 frame at IOVA 0x10000000.
 */

#include "cam_internal.h"

#include <string.h>

#define SMR_VALID (1u << 31)
#define PAGE_ROOT 0u
#define PAGE_MIDDLE 1u
#define PAGE_LEAF 2u
#define PAGE_FRAME 3u
#define PAGE_COUNT 4u

static struct {
    unsigned ready;
    unsigned attempted;
    unsigned published;
    unsigned bank_touched;
    unsigned saved_count;
    uint32_t cb;
    uint32_t smr;
    uint32_t cb_base;
    uint32_t gr1;
    uint32_t bits;
    uint32_t old_smr;
    uint32_t old_s2cr;
    uint32_t frame_pages;
    struct {
        uint64_t va;
        uint64_t pa;
        uint32_t size;
    } pages[PAGE_COUNT];
    struct {
        uint32_t off;
        uint32_t wide;
        uint64_t old;
    } saved[16];
} g_smmu;

static inline uint32_t sm_rd(uint32_t off) { return cam_rd(g_smmu_va, off); }
static inline void sm_wr(uint32_t off, uint32_t v) { cam_wr(g_smmu_va, off, v); }

static void sm_wr64(uint32_t off, uint64_t v) {
    *(volatile uint64_t *)(g_smmu_va + off) = v;
    cam_mb();
}

static uint64_t sm_rd64(uint32_t off) {
    return *(volatile uint64_t *)(g_smmu_va + off);
}

static int sm_sync(void) {
    sm_wr(g_smmu.cb_base + 0x610, g_smmu.cb + 1);
    sm_wr(g_smmu.cb_base + 0x7f0, 0xffffffffu);
    cam_mb();
    uint64_t deadline = cam_now_ms() + 20u;
    for (unsigned i = 0; i < 2000u; i++) {
        if (!(sm_rd(g_smmu.cb_base + 0x7f4) & 1u)) {
            return 0;
        }
        if (cam_now_ms() >= deadline) {
            break;
        }
        cam_delay_us(10);
    }
    return -1;
}

static int sm_save_write(uint32_t off, uint64_t value, uint32_t wide) {
    if (g_smmu.saved_count ==
        sizeof(g_smmu.saved) / sizeof(g_smmu.saved[0])) {
        return -1;
    }
    g_smmu.saved[g_smmu.saved_count].off = off;
    g_smmu.saved[g_smmu.saved_count].wide = wide;
    g_smmu.saved[g_smmu.saved_count].old =
        wide ? sm_rd64(off) : sm_rd(off);
    g_smmu.saved_count++;
    if (off >= g_smmu.cb_base && off < g_smmu.cb_base + 4096u) {
        g_smmu.bank_touched = 1;
    }
    if (wide) {
        sm_wr64(off, value);
    } else {
        sm_wr(off, (uint32_t)value);
    }
    return 0;
}

static void smmu_restore_partial(void) {
    if (g_smmu.published) {
        sm_wr(0x800 + 4 * g_smmu.smr, g_smmu.old_smr);
    }
    if (g_smmu.bank_touched) {
        sm_wr(g_smmu.cb_base, 0);
        (void)sm_sync();
    }
    while (g_smmu.saved_count) {
        unsigned i = --g_smmu.saved_count;
        if (g_smmu.saved[i].wide) {
            sm_wr64(g_smmu.saved[i].off, g_smmu.saved[i].old);
        } else {
            sm_wr(g_smmu.saved[i].off, (uint32_t)g_smmu.saved[i].old);
        }
    }
    if (g_smmu.published) {
        sm_wr(0xc00 + 4 * g_smmu.smr, g_smmu.old_s2cr);
    }
    g_smmu.published = 0;
    g_smmu.bank_touched = 0;
}

void *cam_smmu_frame_va(void) {
    return g_smmu.ready ? (void *)(uintptr_t)g_smmu.pages[PAGE_FRAME].va : 0;
}

uint64_t cam_smmu_frame_iova(void) {
    return g_smmu.ready ? CAM_IOVA_BASE : 0;
}

void cam_smmu_dump_fault(void) {
    if (!g_smmu.ready) {
        return;
    }
    cam_log("[camera] SMMU CB=%u FSR=%x FAR=%llx SYNR=%x,%x GFSR=%x\n",
            g_smmu.cb, sm_rd(g_smmu.cb_base + 0x58),
            (unsigned long long)sm_rd64(g_smmu.cb_base + 0x60),
            sm_rd(g_smmu.cb_base + 0x68), sm_rd(g_smmu.cb_base + 0x6c),
            sm_rd(0x48));
}

void cam_smmu_scan_faults(void) {
    if (!g_smmu_va) {
        return;
    }
    uint32_t id1 = sm_rd(0x24);
    unsigned shift = (id1 >> 31) ? 16 : 12;
    unsigned pages = 1u << (((id1 >> 28) & 7u) + 1u);
    unsigned banks = id1 & 255u;
    cam_log("[camera] SMMU banks=%u GFSR=%x\n", banks, sm_rd(0x48));
    for (unsigned n = 0; n < banks; n++) {
        uint32_t base = (pages + n) << shift;
        uint32_t fsr = sm_rd(base + 0x58);
        if (fsr) {
            cam_log("[camera] CB%u FSR=%x FAR=%llx SYNR=%x,%x\n", n, fsr,
                    (unsigned long long)sm_rd64(base + 0x60),
                    sm_rd(base + 0x68), sm_rd(base + 0x6c));
        }
    }
}

static int smmu_acquire(uint32_t frame_bytes) {
    static const uint8_t bits[] = {32, 36, 40, 42, 44, 48};
    if (g_smmu.ready) {
        return 0;
    }
    if (g_smmu.attempted || !frame_bytes) {
        return -1;
    }
    g_smmu.attempted = 1;
    g_smmu.frame_pages = (frame_bytes + 4095u) / 4096u;
    if (g_smmu.frame_pages > 512u) {
        return -1;
    }
    uint32_t id0 = sm_rd(0x20), id1 = sm_rd(0x24), id2 = sm_rd(0x28);
    uint32_t scr0 = sm_rd(0);
    unsigned shift = (id1 >> 31) ? 16 : 12;
    unsigned pages = 1u << (((id1 >> 28) & 7u) + 1u);
    unsigned banks = id1 & 255u, routes = id0 & 255u;
    unsigned first_bank = (id1 >> 16) & 255u;
    if (!(id0 & (1u << 30)) || !(id0 & (1u << 27)) || !banks || !routes ||
        !(id2 & (1u << 12)) || (id2 & 15u) > 5 || ((id2 >> 4) & 15u) > 5 ||
        ((id2 >> 8) & 15u) > 5 || (scr0 & 9u) ||
        ((uint64_t)(pages + banks) << shift) > 0x100000u) {
        cam_log("[camera] SMMU unsupported geometry\n");
        goto fail;
    }
    unsigned min_idx = (id2 & 15u) < ((id2 >> 4) & 15u) ? id2 & 15u
                                                         : (id2 >> 4) & 15u;
    g_smmu.bits = bits[min_idx];
    uint8_t reserved[256];
    memset(reserved, 0, sizeof(reserved));
    g_smmu.smr = routes;
    for (unsigned i = 0; i < routes; i++) {
        uint32_t smr = sm_rd(0x800 + 4 * i);
        uint32_t s2cr = sm_rd(0xc00 + 4 * i);
        if (smr & SMR_VALID) {
            if (((s2cr >> 16) & 3u) == 0) {
                reserved[s2cr & 255u] = 1;
            }
            if (!((smr ^ CAM_SID) & ~((smr >> 16) & 0x7fffu) & 0x7fffu)) {
                cam_log("[camera] SMMU SID overlaps SMR=%u\n", i);
                goto fail;
            }
        } else if (g_smmu.smr == routes) {
            g_smmu.smr = i;
        }
    }
    if (g_smmu.smr == routes) {
        cam_log("[camera] SMMU no free SMR\n");
        goto fail;
    }
    for (g_smmu.cb = first_bank; g_smmu.cb < banks; g_smmu.cb++) {
        if (!reserved[g_smmu.cb] &&
            !(sm_rd((pages + g_smmu.cb) << shift) & 1u)) {
            break;
        }
    }
    if (g_smmu.cb == banks) {
        cam_log("[camera] SMMU no free CB\n");
        goto fail;
    }
    g_smmu.gr1 = 1u << shift;
    g_smmu.cb_base = (pages + g_smmu.cb) << shift;
    g_smmu.old_smr = sm_rd(0x800 + 4 * g_smmu.smr);
    g_smmu.old_s2cr = sm_rd(0xc00 + 4 * g_smmu.smr);
    for (unsigned i = 0; i < PAGE_COUNT; i++) {
        uint32_t size = i == PAGE_FRAME ? g_smmu.frame_pages * 4096u : 4096u;
        long va = rt_dma_alloc(size, 4096u);
        long pa = va > 0 ? rt_phys((const void *)(uintptr_t)va) : -1;
        if (va <= 0 || pa <= 0 || ((uint64_t)pa & 4095u) ||
            (uint64_t)pa >= (1ULL << g_smmu.bits) ||
            size > (1ULL << g_smmu.bits) - (uint64_t)pa) {
            cam_log("[camera] DMA page %u alloc failed va=%ld pa=%ld\n", i, va,
                    pa);
            goto fail;
        }
        g_smmu.pages[i].va = (uint64_t)va;
        g_smmu.pages[i].pa = (uint64_t)pa;
        g_smmu.pages[i].size = size;
        memset((void *)(uintptr_t)va, 0, size);
    }
    uint64_t *root = (uint64_t *)(uintptr_t)g_smmu.pages[PAGE_ROOT].va;
    uint64_t *middle = (uint64_t *)(uintptr_t)g_smmu.pages[PAGE_MIDDLE].va;
    uint64_t *leaf = (uint64_t *)(uintptr_t)g_smmu.pages[PAGE_LEAF].va;
    root[CAM_IOVA_BASE >> 30] = g_smmu.pages[PAGE_MIDDLE].pa | 3ULL;
    middle[(CAM_IOVA_BASE >> 21) & 511u] = g_smmu.pages[PAGE_LEAF].pa | 3ULL;
    for (unsigned i = 0; i < g_smmu.frame_pages; i++) {
        leaf[i] = (g_smmu.pages[PAGE_FRAME].pa + 4096ULL * i) | 0xe43ULL |
                  (3ULL << 53);
    }
    cam_mb();
    uint64_t ttbr = g_smmu.pages[PAGE_ROOT].pa |
                    ((uint64_t)(g_smmu.cb + 1) << 48);
    uint32_t base = g_smmu.cb_base;
    if (sm_save_write(g_smmu.gr1 + 4 * g_smmu.cb, 0x1f300, 0) ||
        sm_save_write(g_smmu.gr1 + 0x800 + 4 * g_smmu.cb, 1, 0) ||
        sm_save_write(base + 0x10, (7u << 15) | (1u << 4) | (id2 & 15u), 0) ||
        sm_save_write(base + 0x30, (1u << 23) | (2u << 12) | 32u, 0) ||
        sm_save_write(base + 0x20, ttbr, 1) ||
        sm_save_write(base + 0x28, (uint64_t)(g_smmu.cb + 1) << 48, 1) ||
        sm_save_write(base + 0x38, 0x44, 0) ||
        sm_save_write(base + 0x3c, 0, 0) || sm_sync() != 0 ||
        sm_save_write(base, 0x27, 0)) {
        goto fail;
    }
    g_smmu.published = 1;
    sm_wr(0xc00 + 4 * g_smmu.smr, g_smmu.cb);
    sm_wr(0x800 + 4 * g_smmu.smr,
          SMR_VALID | CAM_SID | (CAM_SMR_MASK << 16));
    sm_wr(g_smmu.cb_base + 0x58, 0xffffffffu);
    sm_wr(0x48, 0xffffffffu);
    cam_mb();
    cam_log("[camera] SMMU ready SID=%x mask=%x CB=%u SMR=%u IOVA=%llx "
            "pages=%u\n",
            CAM_SID, CAM_SMR_MASK, g_smmu.cb, g_smmu.smr,
            (unsigned long long)CAM_IOVA_BASE, g_smmu.frame_pages);
    g_smmu.ready = 1;
    return 0;
fail:
    smmu_restore_partial();
    return -1;
}

int cam_smmu_acquire(uint32_t frame_bytes) {
    return smmu_acquire(frame_bytes);
}
