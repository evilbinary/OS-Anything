/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Shared POSIX per-process state and scheduling glue.  Modules call back via
 * the registered hooks without depending on each other or on the syscall
 * aggregator.
 */

#include "posix_core.h"
#include "process.h"
#include "pmm.h"
#include "cpu.h"
#include "sched.h"
#include "smp.h"
#include "usercopy.h"
#include "syscall.h"

void *memset(void *dst, int c, unsigned long n);

#define OA_SCHED_PIDS 64

static oa_posix_proc_t *g_procs[OA_POSIX_PID_BUCKETS];
static oa_aspace_t g_idle_space;
static void (*g_signal_deliver)(unsigned long *frame);
static void (*g_exit_hook)(int status, const char *reason);
static void (*g_cleanup_hook)(int pid);

int posix_core_init(void) {
    memset(g_procs, 0, sizeof(g_procs));
    g_idle_space = 0;
    g_signal_deliver = 0;
    g_exit_hook = 0;
    g_cleanup_hook = 0;
    return 0;
}

oa_posix_proc_t *posix_core_state(int pid, int create) {
    if (pid <= 0) {
        return 0;
    }
    unsigned int bucket = (unsigned int)pid % OA_POSIX_PID_BUCKETS;
    for (oa_posix_proc_t *p = g_procs[bucket]; p; p = p->next) {
        if (p->pid == pid) {
            return p;
        }
    }
    if (!create) {
        return 0;
    }
    oa_posix_proc_t *p = pmm_alloc();
    if (!p) {
        return 0;
    }
    memset(p, 0, 4096);
    p->pid = pid;
    for (int fd = 0; fd < 3; fd++) {
        p->redirect[fd] = -1;
    }
    p->next = g_procs[bucket];
    g_procs[bucket] = p;
    return p;
}

int posix_core_pid_valid(int pid) {
    return pid > 0 && posix_core_state(pid, 1) != 0;
}

int posix_core_copy_path(char *dst, unsigned long size, long ptr) {
    if (!ptr || size == 0) {
        return -22;
    }
    if (copy_from_user(dst, (const void *)ptr, size - 1) != 0) {
        return -14;
    }
    dst[size - 1] = 0;
    return 0;
}

void posix_core_set_idle_space(oa_aspace_t space) {
    g_idle_space = space;
}

int posix_core_pick_next(int current) {
    (void)current;
    int pids[OA_SCHED_PIDS];
    int count = 0;
    for (oa_pid_t pid = process_first();
         pid > 0 && count < OA_SCHED_PIDS;
         pid = process_next(pid)) {
        if (process_is_available(pid)) {
            pids[count++] = (int)pid;
        }
    }
    int next = sched_pick_pid((int)cpu_id(), pids, count);
    return next > 0 ? next : 0;
}

void posix_core_idle_release(oa_aspace_t old_space) {
    process_set_current(0);
    if (g_idle_space && aspace_current() != g_idle_space) {
        aspace_switch(g_idle_space);
    }
    if (old_space) {
        aspace_destroy(old_space);
    }
    process_reap_orphans();
    smp_unlock_all();
    cpu_irq_enable();
    for (;;) {
        cpu_wfi();
    }
}

void posix_core_set_signal_hook(void (*deliver)(unsigned long *frame)) {
    g_signal_deliver = deliver;
}

void posix_core_deliver_signal(unsigned long *frame) {
    if (g_signal_deliver) {
        g_signal_deliver(frame);
    }
}

void posix_core_switch_frame(void *frame) {
    if (g_signal_deliver) {
        g_signal_deliver((unsigned long *)frame);
    }
    syscall_set_switch_frame(frame);
}

void posix_core_set_exit_hook(void (*exit_fn)(int status, const char *reason)) {
    g_exit_hook = exit_fn;
}

void posix_core_terminate(int status, const char *reason) {
    if (g_exit_hook) {
        g_exit_hook(status, reason);
    }
}

void posix_core_set_cleanup_hook(void (*cleanup)(int pid)) {
    g_cleanup_hook = cleanup;
}

void posix_core_cleanup_process(int pid) {
    if (g_cleanup_hook) {
        g_cleanup_hook(pid);
    }
}
