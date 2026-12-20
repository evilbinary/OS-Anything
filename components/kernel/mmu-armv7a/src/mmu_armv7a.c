/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A short-descriptor MMU: 1 MiB identity sections for kernel/MMIO.
 * Per-process 4 KiB user mappings live in aspace-armv7a; every address space
 * starts from the same kernel identity map filled by mmu_fill_kernel_map().
 */

#include "mmu.h"
#include "cpu.h"

#define MMU_SECTION 0x2UL
#define MMU_AP_FULL (3UL << 10)
#define MMU_S (1UL << 16)
#define MMU_XN (1UL << 4)
#define MMU_B (1UL << 2)
#define MMU_C (1UL << 3)
/* Normal WB cacheable, executable, full access. */
#define MMU_NORMAL (MMU_SECTION | MMU_AP_FULL | MMU_C | MMU_B | MMU_S)
/* Shareable Device, executable-never, full access. */
#define MMU_DEVICE (MMU_SECTION | MMU_AP_FULL | MMU_B | MMU_XN | MMU_S)

static unsigned long g_l1[4096] __attribute__((aligned(16384)));
static oa_mem_map_t g_platform_map;
static int g_initialized;

extern void mmu_cache_clean_invalidate_all(void);
extern void mmu_icache_invalidate_all(void);

void mmu_fill_kernel_map(unsigned long *l1) {
    if (!l1) {
        return;
    }
    for (int i = 0; i < 4096; i++) {
        l1[i] = 0;
    }
    const oa_mem_region_t *regions = g_platform_map.regions;
    unsigned long count = g_platform_map.count;
    if (!regions || !count) {
        return;
    }
    for (unsigned long r = 0; r < count; r++) {
        if (!regions[r].size) {
            continue;
        }
        unsigned long start = regions[r].base >> 20;
        /* Use 64-bit arithmetic: an MMIO region may end exactly at 4 GiB
         * (e.g. 0xff000000 + 0x01000000), which overflows 32-bit ulong. */
        unsigned long long limit =
            (unsigned long long)regions[r].base + regions[r].size;
        if (limit > 0x100000000ULL) {
            limit = 0x100000000ULL;
        }
        unsigned long end =
            (unsigned long)((limit + 0xFFFFFULL) >> 20);
        unsigned long attr = regions[r].type == OA_MEM_MMIO ? MMU_DEVICE
                                                            : MMU_NORMAL;
        for (unsigned long index = start; index < end && index < 4096;
             index++) {
            l1[index] = (index << 20) | attr;
        }
    }
}

int mmu_init(const oa_mem_map_t *map) {
    if (map) {
        g_platform_map = *map;
        mmu_fill_kernel_map(g_l1);
    } else if (!g_initialized) {
        return -22;
    }
    /* Secondary CPUs reuse the boot CPU's already-built L1 table; do not
     * refill shared page tables while CPU0 may be walking them. */
    unsigned long l1_phys = (unsigned long)g_l1;
    unsigned long zero = 0;
    unsigned long dacr = 1; /* domain 0 client */
    unsigned long ttbcr = 0; /* short descriptor, TTBR0 covers 4 GiB */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 2" :: "r"(ttbcr) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 0"
                     :: "r"(l1_phys | OA_MMU_TTB_FLAGS_SMP) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" :: "r"(dacr) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c8, c7, 0" :: "r"(zero) : "memory");
    cpu_barrier();
    g_initialized = 1;
    return 0;
}

int mmu_enable(void) {
    /* Make LDREX/STREX, cache maintenance and TLB broadcast operations
     * coherent across the Cortex-A7 cluster. */
    unsigned long actlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 1" : "=r"(actlr));
    actlr |= (1UL << 6); /* ACTLR.SMP */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 1" :: "r"(actlr) : "memory");
    cpu_barrier();

    /* Drop any firmware/reset leftovers before turning C/I on. */
    mmu_cache_clean_invalidate_all();
    mmu_icache_invalidate_all();

    unsigned long sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr &= ~(1UL << 1);  /* A=0: allow unaligned accesses */
    sctlr |= (1UL << 2);   /* C=1: data cache on */
    sctlr |= (1UL << 12);  /* I=1: instruction cache on */
    sctlr |= 1UL;          /* M=1 */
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
    return (entry & 0xFFF00000UL) | (va & 0xFFFFFUL);
}

unsigned long mmu_page_size(void) {
    return 4096;
}
