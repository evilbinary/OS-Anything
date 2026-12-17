/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARMv5 (VMSAv5) short-descriptor MMU: 1 MiB identity sections.
 */

#include "mmu.h"
#include "cpu.h"

#define MMU_SECTION 0x2UL
#define MMU_AP_FULL 0xC00UL
/* ARMv5 section: bit3=B, bit2=C, AP[1:0]=0b11 (full access). */
#define MMU_NORMAL (MMU_SECTION | MMU_AP_FULL | (1UL << 3) | (1UL << 2))
#define MMU_DEVICE (MMU_SECTION | MMU_AP_FULL)

static unsigned long g_l1[4096] __attribute__((aligned(16384)));
static oa_mem_map_t g_platform_map;
static int g_initialized;

int mmu_init(const oa_mem_map_t *map) {
    if (map) {
        g_platform_map = *map;
    } else if (!g_initialized) {
        return -22;
    }
    for (int i = 0; i < 4096; i++) {
        g_l1[i] = 0;
    }
    const oa_mem_region_t *regions = g_platform_map.regions;
    unsigned long count = g_platform_map.count;
    if (regions && count) {
        for (unsigned long r = 0; r < count; r++) {
            if (!regions[r].size) {
                continue;
            }
            unsigned long first = regions[r].base >> 20;
            unsigned long last =
                (regions[r].base + regions[r].size + 0xFFFFFUL) >> 20;
            unsigned long attr = regions[r].type == OA_MEM_MMIO
                                     ? MMU_DEVICE
                                     : MMU_NORMAL;
            for (unsigned long index = first; index < last && index < 4096;
                 index++) {
                g_l1[index] = (index << 20) | attr;
            }
        }
    }
    unsigned long l1_phys = (unsigned long)g_l1;
    unsigned long zero = 0;
    unsigned long dacr = 1;
    /* TTBR0, DACR=client for domain 0, invalidate TLBs.  ARM926 has no TTBCR
     * (unlike ARMv6/v7), so leave it untouched. */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 0" :: "r"(l1_phys) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" :: "r"(dacr) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c8, c7, 0" :: "r"(zero) : "memory");
    cpu_barrier();
    g_initialized = 1;
    return 0;
}

int mmu_enable(void) {
    unsigned long sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr |= 1UL; /* M */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr) : "memory");
    cpu_barrier();
    return 0;
}

int mmu_disable(void) {
    unsigned long sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr &= ~1UL;
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr) : "memory");
    cpu_barrier();
    return 0;
}

unsigned long mmu_translate(unsigned long va) {
    unsigned long index = va >> 20;
    if (index >= 4096) {
        return 0;
    }
    unsigned long entry = g_l1[index];
    if ((entry & 0x3UL) != MMU_SECTION) {
        return 0;
    }
    return va;
}

unsigned long mmu_page_size(void) {
    return 4096;
}
