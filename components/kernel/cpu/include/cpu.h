/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_CPU_H
#define OA_CPU_H

void cpu_irq_enable(void);
void cpu_irq_disable(void);
unsigned int cpu_id(void);
unsigned long cpu_flags_save(void);
void cpu_flags_restore(unsigned long flags);
void cpu_wfi(void);
void cpu_halt(void) __attribute__((noreturn));
/* Power off the machine; the arch/board implementation selects the method. */
void cpu_poweroff(void);
/* Select the ARM PSCI conduit used by cpu_poweroff(): 0=HVC, 1=SMC. */
void cpu_psci_set_smc(unsigned int smc);
void cpu_barrier(void);
void cpu_icache_invalidate(void);
void cpu_cache_clean_range(unsigned long start, unsigned long end);
void cpu_cache_invalidate_range(unsigned long start, unsigned long end);
void cpu_counter_user_enable(void);
unsigned long long cpu_counter_freq(void);
unsigned long long cpu_counter_read(void);
unsigned long cpu_get_tls(void);
unsigned long cpu_fault_addr(unsigned long syndrome);

#endif
