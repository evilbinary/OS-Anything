/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * process-mt demo: creates a supervisor process and a child process through
 * process-mt.v1 (backed by thread.v1), runs a worker thread in the child
 * thread group, and waits for the group exit.  kernel-pro + sched-thread.v1
 * rotate the underlying threads on timer ticks.
 */

#include "kernel.h"
#include "process_mt.h"
#include "thread.h"
#include "aspace.h"
#include "serial.h"
#include "timer.h"
#include "cpu.h"

#define DEMO_STACK_SIZE 4096

static unsigned char g_supervisor_stack[DEMO_STACK_SIZE]
    __attribute__((aligned(16)));
static unsigned char g_child_stack[DEMO_STACK_SIZE] __attribute__((aligned(16)));
static unsigned char g_worker_stack[DEMO_STACK_SIZE] __attribute__((aligned(16)));

static void put_signed(long long value) {
    if (value < 0) {
        serial_putc('-');
        value = -value;
    }
    serial_putu((unsigned long long)value);
}

static void supervisor_entry(void *arg);

static void worker_entry(void *arg) {
    (void)arg;
    process_mt_pid_t pid = process_mt_current();
    serial_puts("[process-mt] worker pid=");
    put_signed(pid);
    serial_puts(" tid=");
    put_signed(thread_current());
    serial_puts("\n");

    unsigned long long start = timer_ticks();
    while (timer_ticks() == start) {
        cpu_wfi();
    }

    serial_puts("[process-mt] worker exit pid=");
    put_signed(pid);
    serial_puts(" code=7\n");
    (void)process_mt_exit(pid, 7);
    for (;;) {
        cpu_wfi();
    }
}

static void child_entry(void *arg) {
    (void)arg;
    process_mt_pid_t pid = process_mt_current();
    serial_puts("[process-mt] child pid=");
    put_signed(pid);
    serial_puts(" tid=");
    put_signed(thread_current());
    serial_puts("\n");

    oa_tid_t worker_tid = thread_create_user(
        pid, worker_entry, (void *)0,
        g_worker_stack + sizeof(g_worker_stack),
        process_mt_aspace(pid),
        OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU |
            OA_THREAD_FLAG_ASPACE | OA_THREAD_FLAG_DETACHED);
    if (worker_tid <= 0) {
        serial_puts("[process-mt] worker spawn failed\n");
        (void)process_mt_exit(pid, -1);
        for (;;) {
            cpu_wfi();
        }
    }
    (void)thread_set_name(worker_tid, "worker");
    serial_puts("[process-mt] child spawn worker tid=");
    put_signed(worker_tid);
    serial_puts("\n");
    (void)thread_exit(thread_current(), 0);
    for (;;) {
        cpu_wfi();
    }
}

static void supervisor_entry(void *arg) {
    (void)arg;
    process_mt_pid_t self = process_mt_current();
    serial_puts("[process-mt] supervisor pid=");
    put_signed(self);
    serial_puts(" tid=");
    put_signed(thread_current());
    serial_puts("\n");

    void *space = aspace_create();
    process_mt_pid_t child = process_mt_create_user(
        child_entry, (void *)0, g_child_stack + sizeof(g_child_stack),
        space);
    if (child <= 0) {
        serial_puts("[process-mt] child spawn failed\n");
        (void)process_mt_exit(self, -1);
        for (;;) {
            cpu_wfi();
        }
    }
    (void)process_mt_set_name(child, "child");
    (void)thread_set_name(thread_current(), "supervisor");

    int code = 0;
    process_mt_pid_t reaped = 0;
    while (reaped == 0) {
        reaped = process_mt_wait(child, &code);
        if (reaped == 0) {
            cpu_wfi();
        }
    }
    serial_puts("[process-mt] wait pid=");
    put_signed(reaped);
    serial_puts(" code=");
    put_signed(code);
    serial_puts("\n");

    serial_puts("[process-mt] supervisor exit\n");
    (void)process_mt_exit(self, 0);
    for (;;) {
        cpu_wfi();
    }
}

int oa_app_start(void) {
    if (process_mt_init() != 0) {
        serial_puts("[process-mt] init failed\n");
        return -1;
    }
    void *space = aspace_create();
    process_mt_pid_t supervisor = process_mt_create_user(
        supervisor_entry, (void *)0,
        g_supervisor_stack + sizeof(g_supervisor_stack), space);
    if (supervisor <= 0) {
        serial_puts("[process-mt] supervisor spawn failed\n");
        return -1;
    }
    (void)process_mt_set_name(supervisor, "supervisor");
    serial_puts("[process-mt] spawn pid=");
    put_signed(supervisor);
    serial_puts("\n");
    return 0;
}
