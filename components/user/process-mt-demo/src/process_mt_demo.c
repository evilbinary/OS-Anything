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
#include "mono_syscall.h"
#include "futex.h"
#include "aspace.h"
#include "serial.h"
#include "timer.h"
#include "cpu.h"

#define DEMO_STACK_SIZE 8192

static unsigned char g_supervisor_stack[DEMO_STACK_SIZE]
    __attribute__((aligned(16)));
static unsigned char g_child_stack[DEMO_STACK_SIZE] __attribute__((aligned(16)));
static unsigned char g_worker_stack[DEMO_STACK_SIZE] __attribute__((aligned(16)));
static volatile unsigned int g_futex_word;

#if defined(__aarch64__)
static long demo_svc6(long nr, long a0, long a1, long a2,
                      long a3, long a4, long a5) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    register long x4 asm("x4") = a3;
    register long x5 asm("x5") = a4;
    register long x6 asm("x6") = a5;
    asm volatile("svc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x6)
                 : "memory");
    return x0;
}

static long demo_sys_write(long fd, const void *buf, unsigned long len) {
    return demo_svc6(OA_MONO_SYS_WRITE, fd, (long)buf, (long)len, 0, 0, 0);
}

static long demo_sys_getpid(void) {
    return demo_svc6(OA_MONO_SYS_GETPID, 0, 0, 0, 0, 0, 0);
}

static long demo_sys_gettid(void) {
    return demo_svc6(OA_MONO_SYS_GETTID, 0, 0, 0, 0, 0, 0);
}

static long demo_sys_exit(long code) {
    return demo_svc6(OA_MONO_SYS_EXIT, code, 0, 0, 0, 0, 0);
}

static long demo_sys_exit_group(long code) {
    return demo_svc6(OA_MONO_SYS_EXIT_GROUP, code, 0, 0, 0, 0, 0);
}

static long demo_sys_set_tls(unsigned long tls) {
    return demo_svc6(OA_MONO_SYS_SET_TLS, (long)tls, 0, 0, 0, 0, 0);
}

static long demo_sys_get_tls(void) {
    return demo_svc6(OA_MONO_SYS_GET_TLS, 0, 0, 0, 0, 0, 0);
}

static long demo_sys_clone(long flags, process_mt_entry_t entry,
                           void *arg, void *stack_top, unsigned long tls) {
    return demo_svc6(OA_MONO_SYS_CLONE, flags, (long)entry, (long)arg,
                     (long)stack_top, (long)tls, 0);
}

static long demo_sys_futex_wait(void *uaddr, unsigned int expected) {
    return demo_svc6(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT, (long)uaddr,
                     (long)expected, 0, 0, 0);
}

static long demo_sys_futex_wake(void *uaddr, int count) {
    return demo_svc6(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE, (long)uaddr,
                     (long)count, 0, 0, 0);
}
#else
static long demo_sys_write(long fd, const void *buf, unsigned long len) {
    if (fd != 1 && fd != 2) {
        return -22;
    }
    serial_write((const char *)buf, len);
    return (long)len;
}

static long demo_sys_getpid(void) {
    return (long)process_mt_current();
}

static long demo_sys_gettid(void) {
    return (long)process_mt_thread_current();
}

static long demo_sys_exit(long code) {
    (void)process_mt_thread_exit(process_mt_thread_current(), (int)code);
    return 0;
}

static long demo_sys_exit_group(long code) {
    (void)process_mt_exit(process_mt_current(), (int)code);
    return 0;
}

static long demo_sys_set_tls(unsigned long tls) {
    return (long)process_mt_thread_set_tls(process_mt_thread_current(), tls);
}

static long demo_sys_get_tls(void) {
    return (long)process_mt_thread_tls(process_mt_thread_current());
}

static long demo_sys_clone(long flags, process_mt_entry_t entry,
                           void *arg, void *stack_top, unsigned long tls) {
    process_mt_pid_t pid = process_mt_current();
    process_mt_tid_t tid = process_mt_thread_create_user(
        pid, entry, arg, stack_top, (unsigned int)flags);
    if (tid <= 0) {
        return (long)tid;
    }
    if (tls != 0 && process_mt_thread_set_tls(tid, tls) != 0) {
        return -22;
    }
    return (long)tid;
}

static long demo_sys_futex_wait(void *uaddr, unsigned int expected) {
    return (long)futex_wait(uaddr, expected);
}

static long demo_sys_futex_wake(void *uaddr, int count) {
    return (long)futex_wake(uaddr, count);
}
#endif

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

    (void)demo_sys_set_tls(0x3000UL);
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
    if (demo_sys_get_tls() == (long)0x3000UL) {
        serial_puts("[syscall-mono] tls ok\n");
    } else {
        serial_puts("[syscall-mono] tls fail\n");
    }
    g_futex_word = 1;
    long woken = demo_sys_futex_wake((void *)&g_futex_word, 1);
    if (woken == 1) {
        serial_puts("[syscall-mono] futex wake ok\n");
    } else {
        serial_puts("[syscall-mono] futex wake fail\n");
    }

    serial_puts("[process-mt] worker exit pid=");
    put_signed(pid);
    serial_puts(" code=0\n");
    (void)demo_sys_exit(0);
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
    (void)demo_sys_set_tls(0x2000UL);
    if (tls_register_ok(0x2000UL) &&
        process_mt_thread_tls(tid) == 0x2000UL) {
        serial_puts("[process-mt] child tls ok\n");
    } else {
        serial_puts("[process-mt] child tls fail\n");
    }

    g_futex_word = 0;
    process_mt_tid_t worker_tid = (process_mt_tid_t)demo_sys_clone(
        OA_PROCESS_MT_THREAD_FLAG_DETACHED, worker_entry, (void *)0,
        g_worker_stack + sizeof(g_worker_stack), 0);
    if (worker_tid <= 0) {
        serial_puts("[process-mt] worker spawn failed\n");
        (void)demo_sys_exit_group(-1);
        for (;;) {
            cpu_wfi();
        }
    }
    serial_puts("[process-mt] child spawn worker tid=");
    put_signed(worker_tid);
    serial_puts("\n");
    if (demo_sys_futex_wait((void *)&g_futex_word, 0) == 0) {
        serial_puts("[syscall-mono] futex ok\n");
    } else {
        serial_puts("[syscall-mono] futex fail\n");
    }
    serial_puts("[process-mt] child exit pid=");
    put_signed(pid);
    serial_puts(" code=7\n");
    (void)demo_sys_exit_group(7);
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
    if (demo_sys_getpid() == (long)self &&
        demo_sys_gettid() == (long)self_tid) {
        serial_puts("[syscall-mono] getpid/gettid ok\n");
    } else {
        serial_puts("[syscall-mono] getpid/gettid fail\n");
    }
    static const char write_msg[] = "[syscall-mono] write ok\n";
    if (demo_sys_write(1, write_msg, sizeof(write_msg) - 1) !=
        (long)(sizeof(write_msg) - 1)) {
        serial_puts("[syscall-mono] write fail\n");
    }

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
    (void)demo_sys_exit_group(0);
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
