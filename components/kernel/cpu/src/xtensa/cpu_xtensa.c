/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32 Xtensa LX6 CPU primitives (QEMU `-machine esp32` baremetal).
 * Interrupt/timer bring-up uses the minimal polled fallback; CCOUNT/PS
 * helpers are intentionally conservative for early boot.
 */

#include "cpu.h"

void cpu_irq_enable(void) {
    unsigned int value;
    __asm__ volatile("rsr %0, intenable" : "=r"(value));
    value |= 1U;
    __asm__ volatile("wsr %0, intenable" :: "r"(value));
    __asm__ volatile("rsync" ::: "memory");
}

void cpu_irq_disable(void) {
    unsigned int value;
    __asm__ volatile("rsr %0, intenable" : "=r"(value));
    value &= ~1U;
    __asm__ volatile("wsr %0, intenable" :: "r"(value));
    __asm__ volatile("rsync" ::: "memory");
}

unsigned int cpu_id(void) {
    return 0;
}

unsigned long cpu_flags_save(void) {
    unsigned int value;
    __asm__ volatile("rsr %0, intenable" : "=r"(value));
    return (unsigned long)value;
}

void cpu_flags_restore(unsigned long flags) {
    __asm__ volatile("wsr %0, intenable" :: "r"((unsigned int)flags));
    __asm__ volatile("rsync" ::: "memory");
}

void cpu_wfi(void) {
    __asm__ volatile("nop" ::: "memory");
}

void cpu_halt(void) {
    for (;;) {
        __asm__ volatile("nop" ::: "memory");
    }
}

void cpu_barrier(void) {
    __asm__ volatile("memw" ::: "memory");
}

void cpu_icache_invalidate(void) {
    cpu_barrier();
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
    cpu_barrier();
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
    cpu_barrier();
}

void cpu_counter_user_enable(void) {
}

unsigned long long cpu_counter_freq(void) {
    return 80000000ULL;
}

unsigned long long cpu_counter_read(void) {
    return 0ULL;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    return 0;
}
void cpu_poweroff(void) {
    cpu_halt();
}

void cpu_psci_set_smc(unsigned int smc) {
    (void)smc;
}
