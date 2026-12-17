/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * x86-64 4-level paging MMU.  Identity maps the mmu_map regions with 2 MiB
 * pages; assumes the regions live in the low 4 GiB identity window.
 */

#include "mmu.h"
#include "cpu.h"

#define PTE_PRESENT (1UL << 0)
#define PTE_RW (1UL << 1)
#define PTE_PWT (1UL << 3)
#define PTE_PCD (1UL << 4)
#define PTE_PS (1UL << 7)
#define PTE_ADDR_MASK 0x000FFFFFFFFFF000UL

#define TABLE_FLAGS (PTE_PRESENT | PTE_RW)
#define PAGE_SIZE_2M 0x00200000UL
#define PAGE_SIZE_4K 0x00001000UL
#define MMU_LIMIT 4UL * 1024UL * 1024UL * 1024UL
#define EFER_MSR 0xC0000080U
#define EFER_LME (1U << 8)

static unsigned long g_pml4[512] __attribute__((aligned(4096)));
static unsigned long g_pdpt[512] __attribute__((aligned(4096)));
static unsigned long g_pd[4][512] __attribute__((aligned(4096)));
static int g_initialized;
static int g_enabled;

static void clear_table(unsigned long *table) {
    for (int i = 0; i < 512; i++) {
        table[i] = 0;
    }
}

static int build_map(const oa_mem_map_t *map) {
    if (!map || !map->regions || map->count == 0) {
        return -22;
    }
    clear_table(g_pml4);
    clear_table(g_pdpt);
    for (int i = 0; i < 4; i++) {
        clear_table(g_pd[i]);
    }
    g_pml4[0] = ((unsigned long)g_pdpt) | TABLE_FLAGS;
    for (int i = 0; i < 4; i++) {
        g_pdpt[i] = ((unsigned long)g_pd[i]) | TABLE_FLAGS;
    }
    const oa_mem_region_t *regions = map->regions;
    for (unsigned long r = 0; r < map->count; r++) {
        if (!regions[r].size || regions[r].base >= MMU_LIMIT) {
            continue;
        }
        unsigned long start =
            regions[r].base & ~(PAGE_SIZE_2M - 1UL);
        unsigned long end =
            (regions[r].base + regions[r].size + PAGE_SIZE_2M - 1UL) &
            ~(PAGE_SIZE_2M - 1UL);
        if (end > MMU_LIMIT) {
            end = MMU_LIMIT;
        }
        unsigned long flags = TABLE_FLAGS | PTE_PS;
        if (regions[r].type == OA_MEM_MMIO) {
            flags |= PTE_PCD | PTE_PWT;
        }
        for (unsigned long addr = start; addr < end; addr += PAGE_SIZE_2M) {
            unsigned int pdpt_index = (unsigned int)((addr >> 30) & 3UL);
            unsigned int pd_index = (unsigned int)((addr >> 21) & 0x1FFUL);
            g_pd[pdpt_index][pd_index] = addr | flags;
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
    unsigned int eax;
    unsigned int edx;
    unsigned long cr0;
    unsigned long cr4;

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1UL << 4) | (1UL << 5); /* PSE | PAE */
    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4) : "memory");

    __asm__ volatile("rdmsr"
                     : "=a"(eax), "=d"(edx)
                     : "c"(EFER_MSR));
    eax |= EFER_LME;
    __asm__ volatile("wrmsr" :: "a"(eax), "d"(edx), "c"(EFER_MSR) : "memory");

    __asm__ volatile("mov %0, %%cr3" :: "r"((unsigned long)g_pml4) : "memory");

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
    if (!g_enabled || va >= MMU_LIMIT) {
        return 0;
    }
    unsigned long pml4e = g_pml4[(va >> 39) & 0x1FFUL];
    if ((pml4e & PTE_PRESENT) == 0) {
        return 0;
    }
    unsigned long pdpte = g_pdpt[(va >> 30) & 0x1FFUL];
    if ((pdpte & PTE_PRESENT) == 0) {
        return 0;
    }
    if (pdpte & PTE_PS) {
        return (pdpte & PTE_ADDR_MASK) | (va & ((1UL << 30) - 1UL));
    }
    unsigned long pde = g_pd[(va >> 30) & 3UL][(va >> 21) & 0x1FFUL];
    if ((pde & PTE_PRESENT) == 0) {
        return 0;
    }
    if (pde & PTE_PS) {
        return (pde & PTE_ADDR_MASK) | (va & (PAGE_SIZE_2M - 1UL));
    }
    return 0;
}

unsigned long mmu_page_size(void) {
    return PAGE_SIZE_4K;
}
