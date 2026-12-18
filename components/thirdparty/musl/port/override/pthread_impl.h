/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Minimal single-threaded pthread placeholder for the musl port.  OS-Anything
 * EL0 processes are single-threaded here, so no TLS/futex ABI is required.
 */

#ifndef OA_MUSL_PTHREAD_IMPL_H
#define OA_MUSL_PTHREAD_IMPL_H

#include "atomic.h"
#include "syscall.h"

#define MAYBE_WAITERS 0x40000000

struct __pthread {
    int tid;
};

static inline struct __pthread *__pthread_self(void) {
    static struct __pthread self = {0};
    return &self;
}

static inline void __wait(volatile int *addr, volatile int *waiters,
                          int val, int priv) {
    (void)addr;
    (void)waiters;
    (void)val;
    (void)priv;
}

static inline void __wake(volatile void *addr, int cnt, int priv) {
    (void)addr;
    (void)cnt;
    (void)priv;
}

static inline void __futexwait(volatile void *addr, int val, int priv) {
    (void)addr;
    (void)val;
    (void)priv;
}

#endif /* OA_MUSL_PTHREAD_IMPL_H */
