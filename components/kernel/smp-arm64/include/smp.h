/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * smp.v1 function-call ABI.
 */

#ifndef OA_SMP_H
#define OA_SMP_H

#define SMP_SELFTEST_IPI (1U << 0)
#define SMP_SELFTEST_TIMER (1U << 1)
#define SMP_SELFTEST_LOCK (1U << 2)
#define SMP_SELFTEST_ALL \
    (SMP_SELFTEST_IPI | SMP_SELFTEST_TIMER | SMP_SELFTEST_LOCK)

typedef void (*smp_secondary_fn)(unsigned int cpu);

int smp_configure(unsigned int timer_irq, unsigned int mpidr_shift,
                  unsigned int psci_smc);
int smp_init(unsigned int cpus, unsigned int start_cpus, void *vector,
             unsigned int timer_hz, unsigned int ipi_irq,
             unsigned int tlb_ipi_irq, const char *tag,
             smp_secondary_fn secondary);
int smp_start(void);
int smp_selftest(unsigned int mask);
int smp_system_reset(void);
int smp_system_poweroff(void);
int smp_handle_irq(unsigned int irq);
int smp_cpu_online(unsigned int cpu);
unsigned int smp_online_count(void);
long smp_debug(int which);
void smp_lock(void);
void smp_unlock(void);
void smp_unlock_all(void);

#endif
