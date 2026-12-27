/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * Generic ARMv8-A / AArch64 stage-1 MMU (VMSAv8-64).
 *
 * The boot component supplies oa_mem_map_t regions; this component maps
 * those regions identity with 1 GiB blocks where a full aligned 1 GiB chunk
 * is covered, and 2 MiB blocks via L2 tables for sub-1 GiB/peripheral windows.
 * When no map is supplied, the legacy QEMU virt layout (RAM at 0x40000000,
 * user blocks at 0x48000000/0x48200000, RK3568 high device window) is kept for
 * the existing baremetal/microkernel profiles.
 */

#include "mmu.h"
#include "cpu.h"

#define MMU_BLOCK_DEVICE 0x401UL
#define MMU_BLOCK_NORMAL 0x705UL
#define MMU_BLOCK_NORMAL_NC 0x709UL
#define MMU_TABLE_DESC 0x3UL
#define MMU_BLOCK_USER 0x745UL

#define MMU_UXN (1UL << 54)
#define MMU_PXN (1UL << 53)

#define MMU_BLOCK_1G 0x40000000UL
#define MMU_BLOCK_2M 0x00200000UL
#define MMU_L1_ENTRIES 512
#define MMU_L2_ENTRIES 512
#define MMU_L2_POOL 8

static unsigned long g_l1[MMU_L1_ENTRIES] __attribute__((aligned(4096)));
static unsigned long g_l2[MMU_L2_ENTRIES] __attribute__((aligned(4096)));
static unsigned long g_l2_pool[MMU_L2_POOL][MMU_L2_ENTRIES]
    __attribute__((aligned(4096)));
static int g_l2_pool_index[MMU_L2_POOL];
static int g_l2_pool_used[MMU_L2_POOL];

static oa_mem_map_t g_platform_map;
static int g_mmu_initialized;

static void clear_table(unsigned long *table) {
    for (int i = 0; i < MMU_L2_ENTRIES; i++) {
        table[i] = 0;
    }
}

static unsigned long *l2_table_for(unsigned int l1_index) {
    for (int i = 0; i < MMU_L2_POOL; i++) {
        if (g_l2_pool_used[i] && g_l2_pool_index[i] == (int)l1_index) {
            return g_l2_pool[i];
        }
    }
    for (int i = 0; i < MMU_L2_POOL; i++) {
        if (!g_l2_pool_used[i]) {
            g_l2_pool_used[i] = 1;
            g_l2_pool_index[i] = (int)l1_index;
            clear_table(g_l2_pool[i]);
            g_l1[l1_index] = (unsigned long)g_l2_pool[i] | MMU_TABLE_DESC;
            return g_l2_pool[i];
        }
    }
    return 0;
}

static void build_default_virt_map(void) {
    clear_table(g_l1);
    clear_table(g_l2);

    /* 0x40000000-0x80000000: 2 MiB blocks, EL1-only by default. */
    for (int i = 0; i < MMU_L2_ENTRIES; i++) {
        g_l2[i] = (0x40000000UL + (unsigned long)i * MMU_BLOCK_2M) |
                  MMU_BLOCK_NORMAL | MMU_UXN;
    }

    /* 0x48000000: user code (EL0 RWX), 0x48200000: user stack (no exec). */
    g_l2[64] = 0x48000000UL | MMU_BLOCK_USER;
    g_l2[65] = 0x48200000UL | MMU_BLOCK_USER | MMU_UXN | MMU_PXN;

    g_l1[0] = 0x00000000UL | MMU_BLOCK_DEVICE; /* low peripherals / holes */
    g_l1[1] = (unsigned long)g_l2 | MMU_TABLE_DESC;
    g_l1[2] = 0x80000000UL | MMU_BLOCK_NORMAL; /* additional RAM */
    /* RK3568 peripherals (GIC 0xfd400000, UART2 0xfe660000, CRU/GPIO)
     * live in the 0xc0000000-0xffffffff 1 GiB block.  QEMU does not use
     * this block, so mapping it as Device-nGnRnE is safe for both. */
    g_l1[3] = 0xC0000000UL | MMU_BLOCK_DEVICE;
}

static int build_from_map(const oa_mem_map_t *map) {
    clear_table(g_l1);
    clear_table(g_l2);
    for (int i = 0; i < MMU_L2_POOL; i++) {
        g_l2_pool_used[i] = 0;
        g_l2_pool_index[i] = 0;
        clear_table(g_l2_pool[i]);
    }
    if (!map || !map->regions || map->count == 0) {
        return -22;
    }
    const oa_mem_region_t *regions = map->regions;
    for (unsigned long r = 0; r < map->count; r++) {
        if (!regions[r].size) {
            continue;
        }
        unsigned long start =
            regions[r].base & ~(MMU_BLOCK_2M - 1UL);
        unsigned long end =
            (regions[r].base + regions[r].size + MMU_BLOCK_2M - 1UL) &
            ~(MMU_BLOCK_2M - 1UL);
        if (end < start) {
            continue;
        }
        unsigned long flags;
        if (regions[r].type == OA_MEM_MMIO) {
            flags = MMU_BLOCK_DEVICE | MMU_UXN | MMU_PXN;
        } else if (regions[r].type == OA_MEM_BUFFER) {
            flags = MMU_BLOCK_NORMAL_NC | MMU_UXN | MMU_PXN;
        } else {
            flags = MMU_BLOCK_NORMAL | MMU_UXN;
        }

        for (unsigned long chunk = start & ~(MMU_BLOCK_1G - 1UL);
             chunk < end && chunk < (MMU_L1_ENTRIES * MMU_BLOCK_1G);
             chunk += MMU_BLOCK_1G) {
            unsigned long chunk_end = chunk + MMU_BLOCK_1G;
            unsigned int l1_index =
                (unsigned int)((chunk >> 30) & (MMU_L1_ENTRIES - 1));
            if (start <= chunk && end >= chunk_end) {
                g_l1[l1_index] = chunk | flags;
                continue;
            }
            unsigned long *l2 = l2_table_for(l1_index);
            if (!l2) {
                return -12;
            }
            unsigned long map_start = start > chunk ? start : chunk;
            unsigned long map_end = end < chunk_end ? end : chunk_end;
            for (unsigned long addr = map_start; addr < map_end;
                 addr += MMU_BLOCK_2M) {
                unsigned long l2_index =
                    (addr - chunk) >> 21;
                if (l2_index < MMU_L2_ENTRIES) {
                    l2[l2_index] = addr | flags;
                }
            }
        }
    }
    return 0;
}

int mmu_init(const oa_mem_map_t *map) {
    int have_map = map && map->regions && map->count > 0;
    if (!have_map && g_mmu_initialized) {
        goto program_regs;
    }
    if (have_map) {
        g_platform_map = *map;
        int rc = build_from_map(map);
        if (rc != 0) {
            return rc;
        }
    } else {
        build_default_virt_map();
    }
    g_mmu_initialized = 1;

program_regs:;
    unsigned long mair = 0x44FF00UL; /* attr0 device-nGnRnE, attr1 normal WB, attr2 normal non-cacheable */
    unsigned long tcr = 25UL | (1UL << 8) | (1UL << 10) | (3UL << 12) |
                        (25UL << 16) | (1UL << 23) | (2UL << 32);

    __asm__ volatile("msr mair_el1, %0" :: "r"(mair));
    __asm__ volatile("msr tcr_el1, %0" :: "r"(tcr));
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"((unsigned long)g_l1));
    __asm__ volatile("msr ttbr1_el1, %0" :: "r"(0UL));
    if (have_map) {
        __asm__ volatile("tlbi vmalle1is" ::: "memory");
    } else {
        __asm__ volatile("tlbi vmalle1" ::: "memory");
    }
    cpu_barrier();
    return 0;
}

int mmu_enable(void) {
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    /* WXN/UWXN must be clear: kernel text is mapped writable in low RAM. */
    sctlr &= ~((1UL << 19) | (1UL << 20) | (1UL << 1) | (1UL << 3));
    sctlr |= (1UL << 0) | (1UL << 2) | (1UL << 12);
    __asm__ volatile("msr sctlr_el1, %0" :: "r"(sctlr) : "memory");
    cpu_barrier();
    return 0;
}

int mmu_disable(void) {
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr &= ~((1UL << 0) | (1UL << 2) | (1UL << 12));
    __asm__ volatile("msr sctlr_el1, %0" :: "r"(sctlr) : "memory");
    cpu_barrier();
    return 0;
}

unsigned long mmu_translate(unsigned long va) {
    unsigned long l1_index = (va >> 30) & (MMU_L1_ENTRIES - 1);
    unsigned long l1_entry = g_l1[l1_index];
    if ((l1_entry & 0x3UL) == 0) {
        return 0;
    }
    if ((l1_entry & 0x3UL) == 0x1UL) {
        return va; /* 1 GiB block */
    }
    if ((l1_entry & 0x3UL) == MMU_TABLE_DESC) {
        unsigned long *l2 = (unsigned long *)(l1_entry & ~0xFFFUL);
        unsigned long l2_index = (va >> 21) & (MMU_L2_ENTRIES - 1);
        if ((l2[l2_index] & 0x1UL) == 0) {
            return 0;
        }
        return va;
    }
    return 0;
}

unsigned long mmu_page_size(void) {
    return 4096;
}
