/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host simulation of the cpu.v1 interface.  Each host thread carries a
 * simulated CPU id (set by smp-sim/context-sim when scheduled), so the
 * reused process/posix code sees a real multi-vCPU topology.
 */

#include "cpu.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif

extern void sim_kernel_quit(void) __attribute__((weak));
extern void context_sim_idle_exit(void) __attribute__((weak));

static unsigned long g_tls;
static unsigned long g_irq_flags = 1;

#ifdef _WIN32
static __thread unsigned int g_cpu_id;
#else
static __thread unsigned int g_cpu_id;
#endif

static unsigned long long host_counter_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    return (unsigned long long)((now.QuadPart * 1000000000ULL) /
                                (unsigned long long)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ULL +
           (unsigned long long)ts.tv_nsec;
#endif
}

static void sim_quit(void) __attribute__((noreturn));
static void sim_quit(void) {
    if (sim_kernel_quit) {
        sim_kernel_quit();
    }
#ifdef _WIN32
    ExitProcess(0);
#else
    _exit(0);
#endif
}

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
    /* Reached from posix idle_release when a CPU has no runnable task.
     * Return the vCPU token to the scheduler (or terminate when all
     * simulated execution contexts have finished). */
    if (context_sim_idle_exit) {
        context_sim_idle_exit();
    }
    sim_quit();
}

void cpu_halt(void) {
    for (;;) {
        sim_quit();
    }
}

void cpu_poweroff(void) {
    sim_quit();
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
    return host_counter_ns();
}

unsigned long cpu_get_tls(void) {
    return g_tls;
}

unsigned long cpu_fault_addr(unsigned long syndrome) {
    (void)syndrome;
    return 0;
}
