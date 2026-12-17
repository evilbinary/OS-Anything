/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * RISC-V 64 Sv39 stage-1 MMU for QEMU virt.
 * Root table uses three 1 GiB gigapages:
 *   0x00000000-0x3fffffff: MMIO (UART/PLIC/CLINT), RW, no execute
 *   0x80000000-0xbfffffff: RAM (OpenSBI/kernel), RWX
 */

#include "mmu.h"
#include "cpu.h"

#define PTE_V (1UL << 0)
#define PTE_R (1UL << 1)
#define PTE_W (1UL << 2)
#define PTE_X (1UL << 3)
#define PTE_A (1UL << 6)
#define PTE_D (1UL << 7)
#define PTE_LEAF_FLAGS (PTE_V | PTE_R | PTE_W | PTE_A | PTE_D)

#define SV39_MODE (8UL << 60)
#define GIGAPAGE_SHIFT 30
#define PTE_PPN_SHIFT 10
#define PAGE_SHIFT 12

static unsigned long g_root[512] __attribute__((aligned(4096)));
static unsigned long g_satp;
static int g_ready;

int mmu_init(const oa_mem_map_t *map) {
    (void)map;
    for (int i = 0; i < 512; i++) {
        g_root[i] = 0;
    }
    g_root[0] = ((0UL >> PAGE_SHIFT) << PTE_PPN_SHIFT) | PTE_LEAF_FLAGS;
    g_root[2] = ((0x80000000UL >> PAGE_SHIFT) << PTE_PPN_SHIFT) |
                PTE_LEAF_FLAGS | PTE_X;
    g_satp = SV39_MODE | ((unsigned long)g_root >> PAGE_SHIFT);
    g_ready = 1;
    cpu_barrier();
    return 0;
}

int mmu_enable(void) {
    if (!g_ready) {
        return -22;
    }
    __asm__ volatile("csrw satp, %0" :: "r"(g_satp) : "memory");
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
    cpu_barrier();
    return 0;
}

int mmu_disable(void) {
    __asm__ volatile("csrw satp, zero" ::: "memory");
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
    cpu_barrier();
    return 0;
}

unsigned long mmu_translate(unsigned long va) {
    if (va < 0x40000000UL) {
        return va;
    }
    if (va >= 0x80000000UL && va < 0xc0000000UL) {
        return va;
    }
    return 0;
}

unsigned long mmu_page_size(void) {
    return 4096;
}
