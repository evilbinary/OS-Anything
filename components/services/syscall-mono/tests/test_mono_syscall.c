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
    (void)tid;
    g_tls = tls;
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
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_EXIT_GROUP, 43, 0, 0, 0, 0,
                                0) == 0);
    CHECK(g_exit_group_pid == 7);
    CHECK(g_exit_group_code == 43);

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
