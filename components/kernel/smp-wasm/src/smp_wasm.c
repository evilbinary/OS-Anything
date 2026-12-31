/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly single-CPU SMP adapter.  Wasm execution is single threaded and
 * processes are scheduled cooperatively on one wasm stack, so the BKL is just
 * a recursion depth counter and no worker threads are created.
 */

#include "smp.h"
#include "cpu.h"
#include "process.h"
#include "sched.h"
#include "context.h"

static int g_initialized;
static int g_started;
static int g_stop;
static int g_bkl_depth;

int smp_configure(unsigned int timer_irq, unsigned int mpidr_shift,
                  unsigned int psci_smc) {
    (void)timer_irq;
    (void)mpidr_shift;
    (void)psci_smc;
    return 0;
}

void smp_lock(void) {
    g_bkl_depth++;
}

void smp_unlock(void) {
    if (g_bkl_depth > 0) {
        g_bkl_depth--;
    }
}

void smp_unlock_all(void) {
    g_bkl_depth = 0;
}

int smp_init(unsigned int cpus, unsigned int start_cpus, void *vector,
             unsigned int timer_hz, unsigned int ipi_irq,
             unsigned int tlb_ipi_irq, const char *tag,
             smp_secondary_fn secondary) {
    (void)cpus;
    (void)start_cpus;
    (void)vector;
    (void)timer_hz;
    (void)ipi_irq;
    (void)tlb_ipi_irq;
    (void)tag;
    (void)secondary;
    g_initialized = 1;
    return 0;
}

int smp_start(void) {
    if (g_started) {
        return 0;
    }
    g_started = 1;
    return 0;
}

int smp_start_primary(void) {
    g_started = 1;
    return 0;
}

int smp_selftest(unsigned int mask) {
    (void)mask;
    return (g_initialized && g_started) ? 0 : -1;
}

int smp_system_reset(void) {
    g_stop = 1;
    cpu_poweroff();
    return 0;
}

int smp_system_poweroff(void) {
    g_stop = 1;
    return 0;
}

int smp_handle_irq(unsigned int irq) {
    (void)irq;
    return 0;
}

int smp_cpu_online(unsigned int cpu) {
    return cpu == 0 && g_started ? 1 : 0;
}

unsigned int smp_online_count(void) {
    return g_started ? 1U : 0U;
}

long smp_debug(int which) {
    (void)which;
    return g_started ? 1 : 0;
}
