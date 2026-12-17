/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARMv5TE (ARM926EJ-S) CPU primitives.  ARMv5 has no CPSIE/CPSID, WFI, DMB
 * or DSB instructions, so barriers and wait-for-interrupt use CP15 ops from
 * the ARM926 TRM (the same sequences YiYiYa's duck/arch/armv5 uses).
 */

#include "cpu.h"

static void cpu_irq_set(unsigned long mask) {
    unsigned long cpsr;
    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    cpsr &= ~0x80UL;
    cpsr |= mask;
    __asm__ volatile("msr cpsr_c, %0" :: "r"(cpsr) : "memory", "cc");
}

void cpu_irq_enable(void) {
    cpu_irq_set(0);
}

void cpu_irq_disable(void) {
    cpu_irq_set(0x80UL);
}

unsigned int cpu_id(void) {
    return 0;
}

unsigned long cpu_flags_save(void) {
    unsigned long flags;
    __asm__ volatile("mrs %0, cpsr" : "=r"(flags));
    return flags;
}

void cpu_flags_restore(unsigned long flags) {
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory", "cc");
}

void cpu_wfi(void) {
    unsigned long zero = 0;
    /* ARM926EJ-S wait-for-interrupt (CP15 c7, c0, 4). */
    __asm__ volatile("mcr p15, 0, %0, c7, c0, 4" :: "r"(zero) : "memory");
}

void cpu_halt(void) {
    for (;;) {
        cpu_wfi();
    }
}

void cpu_barrier(void) {
    unsigned long zero = 0;
    /* Drain write buffer (DSB) then synchronise instruction stream (ISB). */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(zero) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 4" :: "r"(zero) : "memory");
}

void cpu_icache_invalidate(void) {
    unsigned long zero = 0;
    /* ARM926 c7,c5,0 invalidates the I-cache without dropping dirty D lines. */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(zero) : "memory");
    cpu_barrier();
}

static unsigned long cpu_cache_line_size(void) {
    unsigned long ctr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 1" : "=r"(ctr));
    return 1UL << ((ctr & 0x3UL) + 3UL);
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    unsigned long line = cpu_cache_line_size();
    if (end <= start) {
        return;
    }
    start &= ~(line - 1UL);
    for (unsigned long mva = start; mva < end; mva += line) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(mva) : "memory");
    }
    cpu_barrier();
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    unsigned long line = cpu_cache_line_size();
    if (end <= start) {
        return;
    }
    start &= ~(line - 1UL);
    for (unsigned long mva = start; mva < end; mva += line) {
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"(mva) : "memory");
    }
    cpu_barrier();
}

void cpu_counter_user_enable(void) {
}

unsigned long long cpu_counter_freq(void) {
    return 1000000ULL;
}

unsigned long long cpu_counter_read(void) {
    return 0;
}
