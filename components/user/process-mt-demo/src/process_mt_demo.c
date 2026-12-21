/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * process-mt demo: creates a supervisor process and a child process through
 * process-mt.v1, runs a worker thread in the child thread group, blocks in
 * process_mt_wait_block for the child exit, and prints the exit code.
 * kernel-pro initializes the process/thread layer and rotates threads on
 * timer ticks.
 */

#include "kernel.h"
#include "process_mt.h"
#include "aspace.h"
#include "serial.h"
#include "timer.h"
#include "cpu.h"

#define DEMO_STACK_SIZE 8192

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

static int tls_register_ok(unsigned long expected) {
#if defined(__riscv) && (__riscv_xlen == 32)
    unsigned long value;
    __asm__ volatile("mv %0, tp" : "=r"(value));
    return value == expected;
#elif defined(__aarch64__)
    unsigned long value;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(value));
    return value == expected;
#else
    (void)expected;
    return 1;
#endif
}

#if defined(__aarch64__)
static process_mt_pid_t demo_create_process(process_mt_entry_t entry,
                                             void *arg, void *stack,
                                             unsigned long stack_size) {
    return process_mt_create(entry, arg, stack, stack, stack_size);
}
#else
static process_mt_pid_t demo_create_process(process_mt_entry_t entry,
                                             void *arg, void *stack,
                                             unsigned long stack_size) {
    (void)stack_size;
    return process_mt_create_user(entry, arg, stack, aspace_create());
}
#endif

static void supervisor_entry(void *arg);

static void worker_entry(void *arg) {
    (void)arg;
    process_mt_pid_t pid = process_mt_current();
    process_mt_tid_t tid = process_mt_thread_current();
    serial_puts("[process-mt] worker pid=");
    put_signed(pid);
    serial_puts(" tid=");
    put_signed(tid);
    serial_puts("\n");

    (void)process_mt_thread_set_tls(tid, 0x3000UL);
    unsigned long long start = timer_ticks();
    while (timer_ticks() == start) {
        cpu_wfi();
    }
    if (tls_register_ok(0x3000UL) &&
        process_mt_thread_tls(tid) == 0x3000UL) {
        serial_puts("[process-mt] worker tls ok\n");
    } else {
        serial_puts("[process-mt] worker tls fail\n");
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
    process_mt_tid_t tid = process_mt_thread_current();
    serial_puts("[process-mt] child pid=");
    put_signed(pid);
    serial_puts(" tid=");
    put_signed(tid);
    serial_puts("\n");
    (void)process_mt_thread_set_tls(tid, 0x2000UL);
    if (tls_register_ok(0x2000UL) &&
        process_mt_thread_tls(tid) == 0x2000UL) {
        serial_puts("[process-mt] child tls ok\n");
    } else {
        serial_puts("[process-mt] child tls fail\n");
    }

    process_mt_tid_t worker_tid = process_mt_thread_create_user(
        pid, worker_entry, (void *)0,
        g_worker_stack + sizeof(g_worker_stack),
        OA_PROCESS_MT_THREAD_FLAG_DETACHED);
    if (worker_tid <= 0) {
        serial_puts("[process-mt] worker spawn failed\n");
        (void)process_mt_exit(pid, -1);
        for (;;) {
            cpu_wfi();
        }
    }
    serial_puts("[process-mt] child spawn worker tid=");
    put_signed(worker_tid);
    serial_puts("\n");
    (void)process_mt_thread_exit(tid, 0);
    for (;;) {
        cpu_wfi();
    }
}

static void supervisor_entry(void *arg) {
    (void)arg;
    process_mt_pid_t self = process_mt_current();
    process_mt_tid_t self_tid = process_mt_thread_current();
    serial_puts("[process-mt] supervisor pid=");
    put_signed(self);
    serial_puts(" tid=");
    put_signed(self_tid);
    serial_puts("\n");
    (void)process_mt_thread_set_tls(self_tid, 0x1000UL);

    process_mt_pid_t child = demo_create_process(
        child_entry, (void *)0, g_child_stack + sizeof(g_child_stack),
        sizeof(g_child_stack));
    if (child <= 0) {
        serial_puts("[process-mt] child spawn failed\n");
        (void)process_mt_exit(self, -1);
        for (;;) {
            cpu_wfi();
        }
    }
    (void)process_mt_set_name(child, "child");

    int code = 0;
    process_mt_pid_t reaped = process_mt_wait_block(child, &code);
    if (tls_register_ok(0x1000UL) &&
        process_mt_thread_tls(self_tid) == 0x1000UL) {
        serial_puts("[process-mt] supervisor tls ok\n");
    } else {
        serial_puts("[process-mt] supervisor tls fail\n");
    }
    if (reaped <= 0) {
        serial_puts("[process-mt] wait failed\n");
    } else {
        serial_puts("[process-mt] wait pid=");
        put_signed(reaped);
        serial_puts(" code=");
        put_signed(code);
        serial_puts("\n");
    }

    serial_puts("[process-mt] supervisor exit\n");
    (void)process_mt_exit(self, 0);
    for (;;) {
        cpu_wfi();
    }
}

int oa_app_start(void) {
    process_mt_pid_t supervisor = demo_create_process(
        supervisor_entry, (void *)0,
        g_supervisor_stack + sizeof(g_supervisor_stack),
        sizeof(g_supervisor_stack));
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
