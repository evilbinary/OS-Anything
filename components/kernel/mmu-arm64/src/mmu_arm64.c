/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "mmu.h"
#include "cpu.h"

#define MMU_BLOCK_DEVICE 0x401UL
#define MMU_BLOCK_NORMAL 0x705UL

static unsigned long g_l1[512] __attribute__((aligned(4096)));

int mmu_init(void) {
    for (int i = 0; i < 512; i++) {
        g_l1[i] = 0;
    }

    g_l1[0] = 0x00000000UL | MMU_BLOCK_DEVICE; /* GIC / UART / peripherals */
    g_l1[1] = 0x40000000UL | MMU_BLOCK_NORMAL; /* kernel RAM */
    g_l1[2] = 0x80000000UL | MMU_BLOCK_NORMAL; /* additional RAM */

    unsigned long mair = 0xFF00UL; /* attr0 device-nGnRnE, attr1 normal WB */
    unsigned long tcr = 25UL | (1UL << 8) | (1UL << 10) | (3UL << 12)
                        | (25UL << 16) | (1UL << 23);

    __asm__ volatile("msr mair_el1, %0" :: "r"(mair));
    __asm__ volatile("msr tcr_el1, %0" :: "r"(tcr));
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"((unsigned long)g_l1));
    __asm__ volatile("msr ttbr1_el1, %0" :: "r"(0UL));
    cpu_barrier();
    return 0;
}

int mmu_enable(void) {
    unsigned long sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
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
