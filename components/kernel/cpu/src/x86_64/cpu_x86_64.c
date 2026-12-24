/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * x86-64 CPU primitives.
 */

#include "cpu.h"

void cpu_irq_enable(void) {
    __asm__ volatile("sti" ::: "memory");
}

void cpu_irq_disable(void) {
    __asm__ volatile("cli" ::: "memory");
}

unsigned int cpu_id(void) {
    unsigned int eax = 1;
    unsigned int ebx = 0;
    unsigned int ecx = 0;
    unsigned int edx = 0;
    __asm__ volatile("cpuid"
                     : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    return (ebx >> 24) & 0xFFU;
}

unsigned long cpu_flags_save(void) {
    unsigned long long flags;
    __asm__ volatile("pushfq\n\tpopq %0" : "=r"(flags) : : "memory");
    return (unsigned long)flags;
}

void cpu_flags_restore(unsigned long flags) {
    unsigned long long value = (unsigned long long)flags;
    __asm__ volatile("pushq %0\n\tpopfq" :: "r"(value) : "memory", "cc");
}

void cpu_wfi(void) {
    __asm__ volatile("hlt" ::: "memory");
}

void cpu_halt(void) {
    __asm__ volatile("cli" ::: "memory");
    for (;;) {
        __asm__ volatile("hlt" ::: "memory");
    }
}

void cpu_barrier(void) {
    __asm__ volatile("mfence" ::: "memory");
}

void cpu_icache_invalidate(void) {
    __asm__ volatile("mfence" ::: "memory");
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    for (unsigned long addr = start & ~63UL; addr < end; addr += 64UL) {
        __asm__ volatile("clflush (%0)" :: "r"(addr) : "memory");
    }
    cpu_barrier();
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    cpu_cache_clean_range(start, end);
}

void cpu_counter_user_enable(void) {
}

unsigned long long cpu_counter_freq(void) {
    /* TSC frequency on QEMU TCG is not architectural; report a nominal 1 GHz. */
    return 1000000000ULL;
}

unsigned long long cpu_counter_read(void) {
    unsigned int lo;
    unsigned int hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | lo;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    unsigned long long cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    return (unsigned long)cr2;
}

void cpu_poweroff(void) {
    /* QEMU q35 / i440fx ACPI poweroff ports. */
    __asm__ volatile("outw %0, %1" : : "a"((unsigned short)0x2000),
                     "Nd"((unsigned short)0x604));
    __asm__ volatile("outw %0, %1" : : "a"((unsigned short)0x2000),
                     "Nd"((unsigned short)0xB004));
    cpu_halt();
}

void cpu_psci_set_smc(unsigned int smc) {
    (void)smc;
}
