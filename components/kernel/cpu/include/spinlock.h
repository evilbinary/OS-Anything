/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_SPINLOCK_H
#define OA_SPINLOCK_H

typedef struct {
    volatile unsigned int locked;
} spinlock_t;

#define SPINLOCK_INIT {0}

#if defined(__arm__) && !defined(__aarch64__)

static inline void spin_lock(spinlock_t *lock) {
    unsigned int tmp;
    unsigned int one = 1;
    __asm__ volatile(
        "1:\n"
        "ldrex %0, [%1]\n"
        "cmp %0, #0\n"
        "bne 1b\n"
        "strex %0, %2, [%1]\n"
        "cmp %0, #0\n"
        "bne 1b\n"
        : "=&r"(tmp)
        : "r"(&lock->locked), "r"(one)
        : "cc", "memory");
}

static inline void spin_unlock(spinlock_t *lock) {
    __asm__ volatile("dmb\n"
                     "str %0, [%1]"
                     :: "r"(0u), "r"(&lock->locked)
                     : "memory");
}

static inline unsigned long spin_lock_irqsave(spinlock_t *lock) {
    unsigned long flags;
    __asm__ volatile("mrs %0, cpsr" : "=r"(flags) :: "memory");
    __asm__ volatile("cpsid i" ::: "memory");
    spin_lock(lock);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t *lock,
                                          unsigned long flags) {
    spin_unlock(lock);
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory", "cc");
}

#elif defined(__aarch64__) && !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)

static inline void spin_lock(spinlock_t *lock) {
    unsigned int tmp;
    unsigned int one = 1;
    __asm__ volatile(
        "1:\n"
        "ldaxr %w0, [%1]\n"
        "cbnz %w0, 1b\n"
        "stxr %w0, %w2, [%1]\n"
        "cbnz %w0, 1b\n"
        : "=&r"(tmp)
        : "r"(&lock->locked), "r"(one)
        : "memory");
}

static inline void spin_unlock(spinlock_t *lock) {
    __asm__ volatile("stlr %w0, [%1]"
                     :: "r"(0u), "r"(&lock->locked)
                     : "memory");
}

static inline unsigned long spin_lock_irqsave(spinlock_t *lock) {
    unsigned long flags;
    __asm__ volatile("mrs %0, daif" : "=r"(flags));
    __asm__ volatile("msr daifset, #2" ::: "memory");
    spin_lock(lock);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t *lock,
                                          unsigned long flags) {
    spin_unlock(lock);
    __asm__ volatile("msr daif, %0" :: "r"(flags) : "memory");
}

#else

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

#endif
