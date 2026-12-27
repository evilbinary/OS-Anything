/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * 32-bit ARM CPU primitives for ARMv5TE (ARM926EJ-S) and ARMv7-A
 * (Cortex-A7/A9).  ARMv5 has no CPSIE/CPSID, WFI, DMB or DSB instructions,
 * so those use CP15 ops from the ARM926 TRM; ARMv7-A uses native instructions.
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
#if defined(__ARM_ARCH_7A__)
    unsigned int mpidr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(mpidr));
    return mpidr & 0x3u;
#else
    return 0;
#endif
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
#if defined(__ARM_ARCH_7A__)
    __asm__ volatile("wfi");
#else
    unsigned long zero = 0;
    /* ARM926EJ-S wait-for-interrupt (CP15 c7, c0, 4). */
    __asm__ volatile("mcr p15, 0, %0, c7, c0, 4" :: "r"(zero) : "memory");
#endif
}

void cpu_halt(void) {
    for (;;) {
        cpu_wfi();
    }
}

void cpu_barrier(void) {
#if defined(__ARM_ARCH_7A__)
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
#else
    unsigned long zero = 0;
    /* Drain write buffer (DSB) then synchronise instruction stream (ISB). */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(zero) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 4" :: "r"(zero) : "memory");
#endif
}

void cpu_icache_invalidate(void) {
    unsigned long zero = 0;
#if defined(__ARM_ARCH_7A__)
    /* Inner-shareable I-cache + branch-predictor invalidate so another core
     * that ran an older task at the same VA cannot execute stale code. */
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 0" :: "r"(zero) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 6" :: "r"(zero) : "memory");
#else
    /* c7,c5,0 invalidates the local I-cache without dropping dirty D lines. */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(zero) : "memory");
#endif
    cpu_barrier();
}

static unsigned long cpu_cache_line_size(void) {
    unsigned long ctr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 1" : "=r"(ctr));
#if defined(__ARM_ARCH_7A__)
    /* ARMv7 CTR: DminLine is bits [19:16], log2 of number of words. */
    return 4UL << ((ctr >> 16) & 0xFUL);
#else
    return 1UL << ((ctr & 0x3UL) + 3UL);
#endif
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
#if defined(__ARM_ARCH_7A__)
    unsigned long freq;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    return freq;
#else
    return 1000000ULL;
#endif
}

unsigned long long cpu_counter_read(void) {
#if defined(__ARM_ARCH_7A__)
    unsigned long lo;
    unsigned long hi;
    __asm__ volatile("mrrc p15, 0, %0, %1, c14"
                     : "=r"(lo), "=r"(hi));
    return ((unsigned long long)hi << 32) | (unsigned long long)lo;
#else
    return 0;
#endif
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
#if defined(__ARM_ARCH_7A__)
    unsigned long ec = (syndrome >> 26) & 0x3fUL;
    unsigned long addr = 0;
    if (ec == 0x24) {
        __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(addr));
    } else if (ec == 0x20) {
        __asm__ volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(addr));
    }
    return addr;
#else
    (void)syndrome;
    return 0;
#endif
}

static unsigned int g_cpu_psci_smc;

void cpu_psci_set_smc(unsigned int smc) {
    g_cpu_psci_smc = smc ? 1U : 0U;
}

extern int oa_board_poweroff(void) __attribute__((weak));

void cpu_poweroff(void) {
    if (oa_board_poweroff && oa_board_poweroff()) {
        cpu_halt();
    }
    unsigned int smc = g_cpu_psci_smc;
    (void)smc;
#if defined(__ARM_ARCH_7A__)
    register unsigned long r0 asm("r0") = 0x84000008UL; /* PSCI SYSTEM_OFF */
    if (smc) {
        __asm__ volatile(".word 0xe1600070" : "+r"(r0) : : "memory");
    } else {
        __asm__ volatile(".word 0xe1400070" : "+r"(r0) : : "memory");
    }
#endif
    cpu_halt();
}
