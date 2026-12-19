/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A single-core smp.v1 compatibility layer.  The kernel keeps the
 * shared scheduler/IPC paths, but RV1103 and the QEMU virt test target are
 * single-core; secondary CPU bring-up and BKL contention are not needed.
 */

#include "smp.h"

int smp_configure(unsigned int timer_irq, unsigned int mpidr_shift,
                  unsigned int psci_smc) {
    if (timer_irq >= 1020 || mpidr_shift > 24 || psci_smc > 1) {
        return -22;
    }
    return 0;
}

int smp_init(unsigned int cpus, unsigned int start_cpus, void *vector,
             unsigned int timer_hz, unsigned int ipi_irq, const char *tag,
             smp_secondary_fn secondary) {
    (void)secondary;
    if (cpus == 0 || start_cpus == 0 || start_cpus > cpus || !vector ||
        timer_hz == 0 || ipi_irq >= 1020 || !tag) {
        return -22;
    }
    return 0;
}

int smp_start(void) {
    return -1; /* single core: no secondary CPUs to start */
}

int smp_selftest(unsigned int mask) {
    (void)mask;
    return -1;
}

int smp_system_reset(void) {
    return 0;
}

int smp_handle_irq(unsigned int irq) {
    (void)irq;
    return 0;
}

int smp_cpu_online(unsigned int cpu) {
    return cpu == 0 ? 1 : 0;
}

unsigned int smp_online_count(void) {
    return 1;
}

void smp_lock(void) {
}

void smp_unlock(void) {
}

void smp_unlock_all(void) {
}
