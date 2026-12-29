/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host multi-vCPU SMP simulation.  Four real host worker threads act as
 * simulated CPUs; user contexts execute concurrently on them while kernel
 * syscall paths are serialized by a real recursive BKL, matching the
 * smp_lock()/smp_unlock() discipline used by the baremetal kernels.
 */

#include "smp.h"
#include "cpu.h"
#include "process.h"
#include "sched.h"
#include "context.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#define SIM_SMP_CPUS 4

static int g_initialized;
static int g_started;
static int g_stop;
static volatile int g_online;

#ifdef _WIN32
static CRITICAL_SECTION g_bkl;
static int g_bkl_ready;
static __thread int tls_bkl_depth;
#else
static pthread_mutex_t g_bkl = PTHREAD_MUTEX_INITIALIZER;
static int g_bkl_ready;
static __thread int tls_bkl_depth;
#endif

static void bkl_init(void) {
    if (g_bkl_ready) {
        return;
    }
#ifdef _WIN32
    InitializeCriticalSection(&g_bkl);
#else
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_bkl, &attr);
    pthread_mutexattr_destroy(&attr);
#endif
    g_bkl_ready = 1;
}

int smp_configure(unsigned int timer_irq, unsigned int mpidr_shift,
                  unsigned int psci_smc) {
    (void)timer_irq;
    (void)mpidr_shift;
    (void)psci_smc;
    return 0;
}

void smp_lock(void) {
    bkl_init();
#ifdef _WIN32
    EnterCriticalSection(&g_bkl);
#else
    pthread_mutex_lock(&g_bkl);
#endif
    tls_bkl_depth++;
}

void smp_unlock(void) {
    if (tls_bkl_depth <= 0) {
        return;
    }
    tls_bkl_depth--;
#ifdef _WIN32
    LeaveCriticalSection(&g_bkl);
#else
    pthread_mutex_unlock(&g_bkl);
#endif
}

void smp_unlock_all(void) {
    while (tls_bkl_depth > 0) {
        tls_bkl_depth--;
#ifdef _WIN32
        LeaveCriticalSection(&g_bkl);
#else
        pthread_mutex_unlock(&g_bkl);
#endif
    }
}

static void vcpu_worker(unsigned int cpu) {
    cpu_sim_set_id(cpu);
    for (;;) {
        smp_lock();
        if (g_stop) {
            smp_unlock();
            break;
        }
        oa_pid_t pid = process_current();
        oa_context_t ctx = 0;
        if (pid > 0) {
            if (process_is_available(pid)) {
                ctx = (oa_context_t)process_context(pid);
            } else {
                pid = 0;
            }
        }
        if (pid <= 0) {
            int pids[64];
            int count = 0;
            for (oa_pid_t p = process_first();
                 p > 0 && count < 64; p = process_next(p)) {
                if (process_is_available(p)) {
                    pids[count++] = (int)p;
                }
            }
            int next = sched_pick_pid((int)cpu, pids, count);
            if (next > 0 && process_set_current((oa_pid_t)next) == 0) {
                pid = (oa_pid_t)next;
                ctx = (oa_context_t)process_context(pid);
            }
        }
        if (ctx) {
            smp_unlock();
            context_sim_cpu_run(ctx, cpu);
            continue;
        }
        smp_unlock();
#ifdef _WIN32
        Sleep(1);
#else
        usleep(1000);
#endif
    }
}

#ifdef _WIN32
static DWORD WINAPI vcpu_thread_proc(LPVOID arg) {
    unsigned int cpu = (unsigned int)(unsigned long long)(ULONG_PTR)arg;
    g_online++;
    vcpu_worker(cpu);
    return 0;
}
#else
static void *vcpu_thread_proc(void *arg) {
    unsigned int cpu = (unsigned int)(unsigned long)(unsigned long long)arg;
    __sync_fetch_and_add(&g_online, 1);
    vcpu_worker(cpu);
    return 0;
}
#endif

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
    bkl_init();
    g_initialized = 1;
    return 0;
}

static int create_worker(unsigned int cpu) {
#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, vcpu_thread_proc,
                             (LPVOID)(ULONG_PTR)cpu, 0, NULL);
    if (th) {
        CloseHandle(th);
        return 0;
    }
    return -1;
#else
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, vcpu_thread_proc,
                            (void *)(unsigned long long)cpu);
    pthread_attr_destroy(&attr);
    return rc == 0 ? 0 : -1;
#endif
}

int smp_start(void) {
    if (g_started) {
        return 0;
    }
    bkl_init();
    g_initialized = 1;
    g_started = 1;
    for (unsigned int cpu = 1; cpu < SIM_SMP_CPUS; cpu++) {
        (void)create_worker(cpu);
    }
    return 0;
}

int smp_start_primary(void) {
    bkl_init();
    if (!g_started) {
        g_started = 1;
        for (unsigned int cpu = 1; cpu < SIM_SMP_CPUS; cpu++) {
            (void)create_worker(cpu);
        }
    }
    return create_worker(0);
}

int smp_selftest(unsigned int mask) {
    (void)mask;
    return g_started && g_online > 0 ? 0 : -1;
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
    return g_started && cpu < SIM_SMP_CPUS && (int)cpu < g_online ? 1 : 0;
}

unsigned int smp_online_count(void) {
    return (unsigned int)g_online;
}

long smp_debug(int which) {
    (void)which;
    return (long)g_online;
}
