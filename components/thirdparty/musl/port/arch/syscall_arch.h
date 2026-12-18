/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * musl architecture syscall entry for OS-Anything.
 *
 * Instead of issuing raw Linux syscalls, every __syscallN routes through
 * __oa_musl_syscall(), which adapts Linux syscall numbers to libuser's
 * backend-independent oa_* API.  This keeps the same musl objects portable
 * across microkernel IPC, kernel-posix syscall and direct backends.
 */

#ifndef OA_MUSL_SYSCALL_ARCH_H
#define OA_MUSL_SYSCALL_ARCH_H

#define __SYSCALL_LL_E(x) (x)
#define __SYSCALL_LL_O(x) (x)

long __oa_musl_syscall(long nr, long a0, long a1, long a2, long a3,
                       long a4, long a5);

static inline long __syscall0(long n) {
    return __oa_musl_syscall(n, 0, 0, 0, 0, 0, 0);
}

static inline long __syscall1(long n, long a) {
    return __oa_musl_syscall(n, a, 0, 0, 0, 0, 0);
}

static inline long __syscall2(long n, long a, long b) {
    return __oa_musl_syscall(n, a, b, 0, 0, 0, 0);
}

static inline long __syscall3(long n, long a, long b, long c) {
    return __oa_musl_syscall(n, a, b, c, 0, 0, 0);
}

static inline long __syscall4(long n, long a, long b, long c, long d) {
    return __oa_musl_syscall(n, a, b, c, d, 0, 0);
}

static inline long __syscall5(long n, long a, long b, long c, long d,
                              long e) {
    return __oa_musl_syscall(n, a, b, c, d, e, 0);
}

static inline long __syscall6(long n, long a, long b, long c, long d,
                              long e, long f) {
    return __oa_musl_syscall(n, a, b, c, d, e, f);
}

static inline long __syscall7(long n, long a, long b, long c, long d,
                              long e, long f, long g) {
    (void)g;
    return __oa_musl_syscall(n, a, b, c, d, e, f);
}

#define IPC_64 0

#endif /* OA_MUSL_SYSCALL_ARCH_H */
