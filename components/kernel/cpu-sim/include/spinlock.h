/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host-sim spinlock using compiler atomics.  The simulated kernel's
 * cooperative scheduler serializes execution, so these locks are only a
 * safety net for host-side helper threads.
 */

#ifndef OA_SPINLOCK_H
#define OA_SPINLOCK_H

typedef struct {
    volatile unsigned int locked;
} spinlock_t;

#define SPINLOCK_INIT {0}

static inline void spin_lock(spinlock_t *lock) {
    while (__atomic_exchange_n(&lock->locked, 1U, __ATOMIC_ACQUIRE) != 0) {
    }
}

static inline void spin_unlock(spinlock_t *lock) {
    __atomic_store_n(&lock->locked, 0U, __ATOMIC_RELEASE);
}

static inline unsigned long spin_lock_irqsave(spinlock_t *lock) {
    spin_lock(lock);
    return 0;
}

static inline void spin_unlock_irqrestore(spinlock_t *lock,
                                          unsigned long flags) {
    (void)flags;
    spin_unlock(lock);
}

#endif
