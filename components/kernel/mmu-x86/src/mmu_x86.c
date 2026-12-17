/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * x86 32-bit paging MMU using 4 MiB PSE pages.
 */

#include "mmu.h"
#include "cpu.h"

#define PTE_PRESENT (1UL << 0)
#define PTE_RW (1UL << 1)
#define PTE_PWT (1UL << 3)
#define PTE_PCD (1UL << 4)
#define PTE_PS (1UL << 7)
#define PTE_ADDR_MASK 0xFFC00000UL

#define PAGE_SIZE_4M 0x00400000UL
#define PAGE_SIZE_4K 0x00001000UL
#define PD_ENTRIES 1024UL

static unsigned long g_pd[PD_ENTRIES] __attribute__((aligned(4096)));
static int g_initialized;
static int g_enabled;

static int build_map(const oa_mem_map_t *map) {
    if (!map || !map->regions || map->count == 0) {
        return -22;
    }
    for (unsigned long i = 0; i < PD_ENTRIES; i++) {
        g_pd[i] = 0;
    }
    const oa_mem_region_t *regions = map->regions;
    for (unsigned long r = 0; r < map->count; r++) {
        if (!regions[r].size) {
            continue;
        }
        unsigned long start =
            regions[r].base & ~(PAGE_SIZE_4M - 1UL);
        unsigned long end =
            (regions[r].base + regions[r].size + PAGE_SIZE_4M - 1UL) &
            ~(PAGE_SIZE_4M - 1UL);
        if (end < start) {
            continue;
        }
        unsigned long flags = PTE_PRESENT | PTE_RW | PTE_PS;
        if (regions[r].type == OA_MEM_MMIO) {
            flags |= PTE_PWT | PTE_PCD;
        }
        for (unsigned long addr = start; addr < end; addr += PAGE_SIZE_4M) {
            unsigned long index = (addr >> 22) & 0x3FFUL;
            g_pd[index] = addr | flags;
        }
    }
    return 0;
}

int mmu_init(const oa_mem_map_t *map) {
    int rc = build_map(map);
    if (rc != 0) {
        return rc;
    }
    g_initialized = 1;
    cpu_barrier();
    return 0;
}

int mmu_enable(void) {
    if (!g_initialized) {
        return -22;
    }
    unsigned long cr0;
    unsigned long cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1UL << 4); /* PSE */
    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4) : "memory");
    __asm__ volatile("mov %0, %%cr3" :: "r"((unsigned long)g_pd) : "memory");
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (1UL << 31) | (1UL << 16); /* PG | WP */
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");
    cpu_barrier();
    g_enabled = 1;
    return 0;
}

int mmu_disable(void) {
    unsigned long cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1UL << 31);
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");
    cpu_barrier();
    g_enabled = 0;
    return 0;
}

unsigned long mmu_translate(unsigned long va) {
    if (!g_enabled) {
        return 0;
    }
    unsigned long index = (va >> 22) & 0x3FFUL;
    unsigned long entry = g_pd[index];
    if ((entry & PTE_PRESENT) == 0) {
        return 0;
    }
    if (entry & PTE_PS) {
        return (entry & PTE_ADDR_MASK) | (va & (PAGE_SIZE_4M - 1UL));
    }
    return 0;
}

unsigned long mmu_page_size(void) {
    return PAGE_SIZE_4K;
}
