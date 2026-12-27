/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32-C3 RISC-V 32 (RV32IMC, M-mode) CPU primitives.
 */

#include "cpu.h"

#define MSTATUS_MIE (1UL << 3)

void cpu_irq_enable(void) {
    /* ESP32-C3 gates its CPU interrupt lines with mstatus.MIE; the standard
     * machine `mie` CSR is not implemented on this core. */
    __asm__ volatile("csrs mstatus, %0" :: "r"(MSTATUS_MIE) : "memory");
}

void cpu_irq_disable(void) {
    __asm__ volatile("csrc mstatus, %0" :: "r"(MSTATUS_MIE) : "memory");
}

unsigned int cpu_id(void) {
    return 0;
}

unsigned long cpu_flags_save(void) {
    unsigned long value;
    __asm__ volatile("csrr %0, mstatus" : "=r"(value));
    return value;
}

void cpu_flags_restore(unsigned long flags) {
    __asm__ volatile("csrw mstatus, %0" :: "r"(flags) : "memory");
}

void cpu_wfi(void) {
    __asm__ volatile("wfi" ::: "memory");
}

void cpu_halt(void) {
    for (;;) {
        __asm__ volatile("wfi" ::: "memory");
    }
}

void cpu_barrier(void) {
    __asm__ volatile("fence rw, rw" ::: "memory");
}

void cpu_icache_invalidate(void) {
    __asm__ volatile("fence.i" ::: "memory");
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
    return 16000000ULL;
}

unsigned long long cpu_counter_read(void) {
    return 0ULL;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    unsigned long mtval = 0;
    __asm__ volatile("csrr %0, mtval" : "=r"(mtval));
    return mtval;
}
void cpu_poweroff(void) {
    cpu_halt();
}

void cpu_psci_set_smc(unsigned int smc) {
    (void)smc;
}
