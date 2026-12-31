/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly single-CPU primitives.  There is one wasm instance/stack, so
 * cpu_id() is always 0; the monotonic counter is provided by the low-level
 * host clock import (millisecond resolution converted to nanoseconds).
 */

#include "cpu.h"

extern unsigned long long oa_host_clock_ns(void)
    __attribute__((import_module("oa"), import_name("clock_ns")));
extern void oa_wasm_quit(void) __attribute__((noreturn));

static unsigned long g_tls;
static unsigned long g_irq_flags = 1;
static unsigned int g_cpu_id;

void cpu_irq_enable(void) {
    g_irq_flags = 1;
}

void cpu_irq_disable(void) {
    g_irq_flags = 0;
}

unsigned int cpu_id(void) {
    return g_cpu_id;
}

void cpu_sim_set_id(unsigned int id) {
    g_cpu_id = id;
}

unsigned long cpu_flags_save(void) {
    unsigned long flags = g_irq_flags;
    g_irq_flags = 0;
    return flags;
}

void cpu_flags_restore(unsigned long flags) {
    g_irq_flags = flags;
}

void cpu_wfi(void) {
    oa_wasm_quit();
}

void cpu_halt(void) {
    oa_wasm_quit();
}

void cpu_poweroff(void) {
    oa_wasm_quit();
}

void cpu_psci_set_smc(unsigned int smc) {
    (void)smc;
}

void cpu_barrier(void) {
#if defined(__GNUC__) || defined(__clang__)
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

void cpu_icache_invalidate(void) {
    cpu_barrier();
}

void cpu_cache_clean_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
}

void cpu_cache_invalidate_range(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
}

void cpu_counter_user_enable(void) {
}

unsigned long long cpu_counter_freq(void) {
    return 1000000000ULL;
}

unsigned long long cpu_counter_read(void) {
    return oa_host_clock_ns();
}

unsigned long cpu_get_tls(void) {
    return g_tls;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    return 0;
}
