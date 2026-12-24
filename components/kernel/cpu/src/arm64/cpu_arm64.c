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
    unsigned int aff0 = (unsigned int)(mpidr & 0xFFUL);
    unsigned int aff1 = (unsigned int)((mpidr >> 8) & 0xFFUL);
    /* Pi5 Cortex-A76 DynamIQ reports the core number in Aff1 (DT reg 0x100,
     * 0x200, 0x300); QEMU virt uses Aff0. */
    if (aff0 == 0 && aff1 != 0) {
        return aff1;
    }
    return aff0;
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

void cpu_icache_invalidate(void) {
    __asm__ volatile("ic iallu" ::: "memory");
    cpu_barrier();
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    for (unsigned long addr = start; addr < end; addr += 64) {
        __asm__ volatile("dc civac, %0" :: "r"(addr) : "memory");
    }
    cpu_barrier();
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    for (unsigned long addr = start & ~63UL; addr < end; addr += 64) {
        __asm__ volatile("dc ivac, %0" :: "r"(addr) : "memory");
    }
    cpu_barrier();
}

void cpu_counter_user_enable(void) {
    unsigned long value = 3UL; /* CNTKCTL_EL1.EL0PCTEN | EL0VCTEN */
    __asm__ volatile("msr cntkctl_el1, %0" :: "r"(value) : "memory");
    __asm__ volatile("isb" ::: "memory");
}

unsigned long long cpu_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

unsigned long long cpu_counter_read(void) {
    unsigned long long count;
    /* Use the virtual counter: EL1 physical-counter access can trap to EL2
     * depending on firmware CNTHCTL_EL2, while CNTVCT_EL0 is the portable
     * EL1 counter source (and shares CNTFRQ on bare metal). */
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(count));
    return count;
}

unsigned long cpu_get_tls(void) {
    unsigned long tls;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(tls));
    return tls;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    unsigned long far;
    __asm__ volatile("mrs %0, far_el1" : "=r"(far));
    return far;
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
    register unsigned long x0 asm("x0") = 0x84000008UL; /* PSCI SYSTEM_OFF */
    if (g_cpu_psci_smc) {
        __asm__ volatile("smc #0" : "+r"(x0) : : "memory");
    } else {
        __asm__ volatile("hvc #0" : "+r"(x0) : : "memory");
    }
    cpu_halt();
}
