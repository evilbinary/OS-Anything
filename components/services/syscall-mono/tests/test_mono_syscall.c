/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for syscall-mono core dispatch and built-in handlers.
 */

#include <stdio.h>

#include "mono_syscall.h"
#include "process_mt.h"
#include "futex.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* ---- stubs for process-mt / thread / timer / serial --------------------- */
static process_mt_pid_t g_pid = 7;
static process_mt_tid_t g_tid = 11;
static unsigned long long g_ticks = 1234;
static int g_exited_tid;
static int g_exit_code;
static process_mt_pid_t g_exit_group_pid;
static int g_exit_group_code;
static unsigned long g_tls;
static int g_tls_tid;
static int g_removed_tid = -1;
static int g_removed_pid = -1;

static process_mt_tid_t g_new_tid = 20;
static process_mt_entry_t g_new_entry;
static void *g_new_arg;
static void *g_new_stack;
static unsigned int g_new_flags;
static void *g_futex_uaddr;
static unsigned int g_futex_value;
static int g_futex_count;
static int g_futex_wait_result;
static int g_futex_wake_result = 1;

static unsigned long g_written_len;

process_mt_pid_t process_mt_current(void) {
    return g_pid;
}

process_mt_tid_t process_mt_thread_current(void) {
    return g_tid;
}

int process_mt_thread_exit(process_mt_tid_t tid, int code) {
    g_exited_tid = tid;
    g_exit_code = code;
    return 0;
}

int process_mt_exit(process_mt_pid_t pid, int code) {
    g_exit_group_pid = pid;
    g_exit_group_code = code;
    return 0;
}

int process_mt_thread_set_tls(process_mt_tid_t tid, unsigned long tls) {
    g_tls_tid = tid;
    g_tls = tls;
    return 0;
}

process_mt_tid_t process_mt_thread_create_user(process_mt_pid_t pid,
                                               process_mt_entry_t entry,
                                               void *arg,
                                               void *user_stack_top,
                                               unsigned int flags) {
    (void)pid;
    g_new_entry = entry;
    g_new_arg = arg;
    g_new_stack = user_stack_top;
    g_new_flags = flags;
    return g_new_tid;
}

int futex_wait(void *uaddr, unsigned int expected) {
    g_futex_uaddr = uaddr;
    g_futex_value = expected;
    return g_futex_wait_result;
}

int futex_wake(void *uaddr, int count) {
    g_futex_uaddr = uaddr;
    g_futex_count = count;
    return g_futex_wake_result;
}

int futex_remove_tid(int tid) {
    g_removed_tid = tid;
    return 0;
}

int futex_remove_pid(int pid) {
    g_removed_pid = pid;
    return 0;
}

unsigned long process_mt_thread_tls(process_mt_tid_t tid) {
    (void)tid;
    return g_tls;
}

unsigned long long timer_ticks(void) {
    return g_ticks;
}

void serial_write(const char *s, unsigned long len) {
    (void)s;
    g_written_len = len;
}

static long custom_handler(long a0, long a1, long a2,
                           long a3, long a4, long a5) {
    return a0 + a1 + a2 + a3 + a4 + a5;
}

int main(void) {
    CHECK(mono_syscall_init() == 0);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                1, 5, 0, 0, 0) == 5);
    CHECK(g_written_len == 5);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 2,
                                1, 1, 0, 0, 0) == 1);
    CHECK(g_written_len == 1);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 3,
                                1, 1, 0, 0, 0) == -22);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                0, 1, 0, 0, 0) == -22);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_TICKS, 0, 0, 0, 0, 0, 0) ==
          1234);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GETPID, 0, 0, 0, 0, 0, 0) ==
          7);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GETTID, 0, 0, 0, 0, 0, 0) ==
          11);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_SET_TLS, 0x9000, 0, 0, 0, 0,
                                0) == 0);
    CHECK(g_tls == 0x9000UL);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GET_TLS, 0, 0, 0, 0, 0, 0) ==
          (long)0x9000);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GET_TLS, 0, 0, 0, 0, 0, 0) ==
          (long)0x9000);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_EXIT, 42, 0, 0, 0, 0, 0) == 0);
    CHECK(g_exited_tid == 11);
    CHECK(g_exit_code == 42);
    CHECK(g_removed_tid == 11);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_EXIT_GROUP, 43, 0, 0, 0, 0,
                                0) == 0);
    CHECK(g_exit_group_pid == 7);
    CHECK(g_exit_group_code == 43);
    CHECK(g_removed_pid == 7);

    /* clone syscall -> process-mt thread create + TLS. */
    g_tls_tid = 0;
    g_tls = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 1, 2, 0, 0x1000,
                                0x777, 0) == 20);
    CHECK((unsigned long)g_new_entry == 2UL);
    CHECK(g_new_arg == 0);
    CHECK((unsigned long)g_new_stack == 0x1000UL);
    CHECK(g_new_flags == 1u);
    CHECK(g_tls_tid == 20);
    CHECK(g_tls == 0x777UL);
    g_pid = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 0, 2, 0, 0x1000,
                                0, 0) == -22);
    g_pid = 7;

    /* futex syscall -> futex_wait/futex_wake. */
    g_futex_wait_result = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x2000, 5, 0, 0, 0) == 0);
    CHECK((unsigned long)g_futex_uaddr == 0x2000UL);
    CHECK(g_futex_value == 5u);
    g_futex_wait_result = -11;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x2000, 6, 0, 0, 0) == -11);
    g_futex_wake_result = 2;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE,
                                0x2000, 2, 0, 0, 0) == 2);
    CHECK(g_futex_count == 2);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, 99,
                                0x2000, 2, 0, 0, 0) == -22);

    CHECK(mono_syscall_dispatch(125, 1, 2, 3, 4, 5, 6) == -38);
    CHECK(mono_syscall_dispatch(OA_MONO_SYSCALL_MAX, 0, 0, 0, 0, 0, 0) ==
          -38);

    CHECK(mono_syscall_register(100, custom_handler) == 0);
    CHECK(mono_syscall_dispatch(100, 1, 2, 3, 4, 5, 6) == 21);
    CHECK(mono_syscall_register(OA_MONO_SYSCALL_MAX, custom_handler) == -22);
    CHECK(mono_syscall_register(100, 0) == -22);

    /* Re-init clears custom handlers and restores built-ins. */
    CHECK(mono_syscall_init() == 0);
    CHECK(mono_syscall_dispatch(100, 1, 2, 3, 4, 5, 6) == -38);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_TICKS, 0, 0, 0, 0, 0, 0) ==
          1234);

    if (failures) {
        printf("syscall-mono: %d test(s) failed\n", failures);
        return 1;
    }
    printf("syscall-mono: all tests passed\n");
    return 0;
}
