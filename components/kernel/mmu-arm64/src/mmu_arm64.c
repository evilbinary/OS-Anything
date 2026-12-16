/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "mmu.h"
#include "cpu.h"

#define MMU_BLOCK_DEVICE 0x401UL
#define MMU_BLOCK_NORMAL 0x705UL

static unsigned long g_l1[512] __attribute__((aligned(4096)));
static unsigned long g_l2[512] __attribute__((aligned(4096)));

#define MMU_UXN (1UL << 54)
#define MMU_PXN (1UL << 53)
#define MMU_BLOCK_USER 0x745UL

static oa_mem_map_t g_platform_map;
static int g_mmu_initialized;

int mmu_init(const oa_mem_map_t *map) {
    if (!map && g_mmu_initialized) {
        goto program_regs;
    }
    for (int i = 0; i < 512; i++) {
        g_l1[i] = 0;
        g_l2[i] = 0;
    }

    /* 0x40000000-0x80000000: 2 MiB blocks, EL1-only by default. */
    for (int i = 0; i < 512; i++) {
        g_l2[i] = (0x40000000UL + (unsigned long)i * 0x200000UL)
                  | MMU_BLOCK_NORMAL | MMU_UXN;
    }

    /* 0x48000000: user code (EL0 RWX), 0x48200000: user stack (no exec). */
    g_l2[64] = 0x48000000UL | MMU_BLOCK_USER;
    g_l2[65] = 0x48200000UL | MMU_BLOCK_USER | MMU_UXN | MMU_PXN;

    g_l1[0] = 0x00000000UL | MMU_BLOCK_DEVICE; /* low peripherals / holes */
    g_l1[1] = (unsigned long)g_l2 | 0x3UL;     /* table descriptor */
    g_l1[2] = 0x80000000UL | MMU_BLOCK_NORMAL; /* additional RAM */
    /* RK3568 peripherals (GIC 0xfd400000, UART2 0xfe660000, CRU/GPIO)
     * live in the 0xc0000000-0xffffffff 1 GiB block.  QEMU does not use
     * this block, so mapping it as Device-nGnRnE is safe for both. */
    g_l1[3] = 0xC0000000UL | MMU_BLOCK_DEVICE;

    if (map) {
        g_platform_map = *map;
    }
    const oa_mem_region_t *regions = g_platform_map.regions;
    unsigned long count = g_platform_map.count;

    if (count && regions) {
        for (unsigned long i = 0; i < count; i++) {
            const oa_mem_region_t *region = &regions[i];
            if (!region->size || (region->base & 0x3FFFFFFFUL) ||
                (region->size & 0x3FFFFFFFUL)) {
                continue;
            }
            unsigned long flags = region->type == OA_MEM_MMIO
                                      ? (MMU_BLOCK_DEVICE | MMU_UXN | MMU_PXN)
                                      : (MMU_BLOCK_NORMAL | MMU_UXN);
            for (unsigned long addr = region->base;
                 addr < region->base + region->size; addr += 0x40000000UL) {
                unsigned long index = addr >> 30;
                if (index < 512) {
                    g_l1[index] = addr | flags;
                }
            }
        }
    }
    g_mmu_initialized = 1;

program_regs:;
    unsigned long mair = 0xFF00UL; /* attr0 device-nGnRnE, attr1 normal WB */
    unsigned long tcr = 25UL | (1UL << 8) | (1UL << 10) | (3UL << 12)
                        | (25UL << 16) | (1UL << 23) | (2UL << 32);

    __asm__ volatile("msr mair_el1, %0" :: "r"(mair));
    __asm__ volatile("msr tcr_el1, %0" :: "r"(tcr));
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"((unsigned long)g_l1));
    __asm__ volatile("msr ttbr1_el1, %0" :: "r"(0UL));
    if (map) {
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
    if (va < 0xC0000000UL) {
        return va;
    }
    return 0;
}

unsigned long mmu_page_size(void) {
    return 4096;
}
