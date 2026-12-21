/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Minimal pthread internal glue for the musl port.  The public pthread
 * implementation lives in port/pthread_port.c; this header only supplies
 * the futex wait/wake helpers used by musl's allocator locks when threads
 * are enabled.
 */

#ifndef OA_MUSL_PTHREAD_IMPL_H
#define OA_MUSL_PTHREAD_IMPL_H

#include "atomic.h"
#include "syscall.h"

#define MAYBE_WAITERS 0x40000000

long oa_futex_wait(void *uaddr, unsigned int value);
long oa_futex_wake(void *uaddr, int count);

struct __pthread {
    int tid;
};

static inline struct __pthread *__pthread_self(void) {
    static struct __pthread self = {0};
    return &self;
}

static inline void __wake(volatile void *addr, int cnt, int priv) {
    (void)priv;
    oa_futex_wake((void *)addr, cnt < 0 ? 0x7fffffff : cnt);
}

static inline void __futexwait(volatile void *addr, int val, int priv) {
    (void)priv;
    (void)oa_futex_wait((void *)addr, (unsigned int)val);
}

static inline void __wait(volatile int *addr, volatile int *waiters,
                          int val, int priv) {
    if (waiters) {
        __atomic_fetch_add((int *)waiters, 1, __ATOMIC_SEQ_CST);
    }
    while (__atomic_load_n((int *)addr, __ATOMIC_SEQ_CST) == val) {
        __futexwait(addr, val, priv);
    }
    if (waiters) {
        __atomic_fetch_sub((int *)waiters, 1, __ATOMIC_SEQ_CST);
    }
}

#endif /* OA_MUSL_PTHREAD_IMPL_H */
