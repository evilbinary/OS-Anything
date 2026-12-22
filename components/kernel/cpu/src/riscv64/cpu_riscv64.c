/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * RISC-V 64 (RV64, S-mode) CPU primitives.
 */

#include "cpu.h"

void cpu_irq_enable(void) {
    unsigned long bit = 1UL << 1; /* sstatus.SIE */
    __asm__ volatile("csrs sstatus, %0" :: "r"(bit) : "memory");
}

void cpu_irq_disable(void) {
    unsigned long bit = 1UL << 1; /* sstatus.SIE */
    __asm__ volatile("csrc sstatus, %0" :: "r"(bit) : "memory");
}

unsigned int cpu_id(void) {
    unsigned long hartid;
    __asm__ volatile("mv %0, tp" : "=r"(hartid));
    return (unsigned int)hartid;
}

unsigned long cpu_flags_save(void) {
    unsigned long flags;
    __asm__ volatile("csrr %0, sstatus" : "=r"(flags));
    return flags;
}

void cpu_flags_restore(unsigned long flags) {
    __asm__ volatile("csrw sstatus, %0" :: "r"(flags) : "memory");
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
    __asm__ volatile("fence rw, rw\n\tfence.i" ::: "memory");
}

void cpu_icache_invalidate(void) {
    __asm__ volatile("fence.i" ::: "memory");
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
    __asm__ volatile("fence rw, rw" ::: "memory");
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
    __asm__ volatile("fence rw, rw" ::: "memory");
}

void cpu_counter_user_enable(void) {
}

unsigned long long cpu_counter_freq(void) {
    /* QEMU virt timebase-frequency is 10 MHz. */
    return 10000000ULL;
}

unsigned long long cpu_counter_read(void) {
    unsigned long long value;
    __asm__ volatile("rdtime %0" : "=r"(value));
    return value;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    unsigned long stval = 0;
    __asm__ volatile("csrr %0, stval" : "=r"(stval));
    return stval;
}
