/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "cpu.h"

void cpu_irq_enable(void) {
    __asm__ volatile("msr daifclr, #2" ::: "memory");
}

void cpu_irq_disable(void) {
    __asm__ volatile("msr daifset, #2" ::: "memory");
}

unsigned int cpu_id(void) {
    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    return (unsigned int)(mpidr & 0xFFUL);
}

unsigned long cpu_flags_save(void) {
    unsigned long flags;
    __asm__ volatile("mrs %0, daif" : "=r"(flags));
    return flags;
}

void cpu_flags_restore(unsigned long flags) {
    __asm__ volatile("msr daif, %0" :: "r"(flags) : "memory");
}

void cpu_wfi(void) {
    __asm__ volatile("wfi");
}

void cpu_halt(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

void cpu_barrier(void) {
    __asm__ volatile("dsb sy; isb" ::: "memory");
}

unsigned long long cpu_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

unsigned long long cpu_counter_read(void) {
    unsigned long long count;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(count));
    return count;
}
