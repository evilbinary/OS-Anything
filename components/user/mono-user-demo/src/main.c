/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Minimal EL0 user program for the monolithic kernel.  It uses libuser's SVC
 * syscall backend plus raw mono syscall numbers for clone/futex/TLS.
 */

#include "libuser.h"

#define OA_MONO_SYS_WRITE 1
#define OA_MONO_SYS_GETPID 39
#define OA_MONO_SYS_EXIT 60
#define OA_MONO_SYS_GETTID 61
#define OA_MONO_SYS_SET_TLS 63
#define OA_MONO_SYS_GET_TLS 64
#define OA_MONO_SYS_CLONE 65
#define OA_MONO_SYS_FUTEX 66
#define OA_MONO_FUTEX_WAIT 0
#define OA_MONO_FUTEX_WAKE 1
#define OA_MONO_CLONE_DETACHED 1

static volatile unsigned int g_futex_word;
static unsigned char g_worker_stack[8192] __attribute__((aligned(16)));

static void user_worker(void *arg) {
    (void)arg;
    (void)oa_syscall(OA_MONO_SYS_SET_TLS, 0x2000L);
    if (oa_syscall(OA_MONO_SYS_GET_TLS, 0) == 0x2000L) {
        oa_puts("[el0] worker tls ok\n");
    } else {
        oa_puts("[el0] worker tls fail\n");
    }
    g_futex_word = 1;
    long woken = oa_syscall6(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE,
                             (long)&g_futex_word, 1, 0, 0, 0);
    if (woken == 1) {
        oa_puts("[el0] worker futex wake ok\n");
    } else {
        oa_puts("[el0] worker futex wake fail\n");
    }
    (void)oa_syscall(OA_MONO_SYS_EXIT, 0);
    for (;;) {
    }
}

int main(void) {
    long pid = oa_syscall(OA_MONO_SYS_GETPID, 0);
    long tid = oa_syscall(OA_MONO_SYS_GETTID, 0);
    if (pid > 0 && tid > 0) {
        oa_puts("[el0] hello\n");
    } else {
        oa_puts("[el0] hello fail\n");
    }
    if (oa_syscall3(OA_MONO_SYS_WRITE, 1, 0x1000L, 4) == -14) {
        oa_puts("[el0] usercopy ok\n");
    } else {
        oa_puts("[el0] usercopy fail\n");
    }

    g_futex_word = 0;
    long worker_tid = oa_syscall6(
        OA_MONO_SYS_CLONE, OA_MONO_CLONE_DETACHED, (long)user_worker, 0,
        (long)(g_worker_stack + sizeof(g_worker_stack)), 0, 0);
    if (worker_tid > 0) {
        oa_puts("[el0] clone ok\n");
    } else {
        oa_puts("[el0] clone fail\n");
    }

    long rc = oa_syscall6(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                          (long)&g_futex_word, 0, 0, 0, 0);
    if (rc == 0) {
        oa_puts("[el0] futex ok\n");
    } else {
        oa_puts("[el0] futex fail\n");
    }
    return 0;
}
