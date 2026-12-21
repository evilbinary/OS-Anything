/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Minimal musl pthread implementation for the monolithic EL0 port.
 * Threads are created with libuser oa_clone(), synchronize with oa_futex_*,
 * and store their TCB pointer in TPIDR_EL0 via oa_set_tls().
 */

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "libc.h"
#include "libuser.h"

#define OA_PTHREAD_KEYS 16
#define OA_PTHREAD_DEFAULT_STACK (64UL * 1024UL)

#define OA_ATTR_STACKSIZE(a) ((a)->__u.__s[0])
#define OA_ATTR_DETACH(a) ((a)->__u.__s[1])

struct __pthread {
    int tid;
    volatile int state; /* 0 running, 1 exited (futex word) */
    int detached;
    void *result;
    void *(*start_routine)(void *);
    void *arg;
    void *stack_base;
    unsigned long stack_size;
    void *tsd[OA_PTHREAD_KEYS];
    int errno_val;
};

static struct __pthread g_main_thread;
static volatile int g_main_ready;
static volatile int g_threads_ready;
static unsigned char g_key_used[OA_PTHREAD_KEYS];
static void (*g_key_dtor[OA_PTHREAD_KEYS])(void *);

/* Static stack used by exiting threads so joiners may unmap the original
 * user stack as soon as the exit state is published. */
unsigned char oa_musl_pthread_exit_stack[1024] __attribute__((aligned(16)));

__attribute__((noreturn, noinline, visibility("hidden")))
void oa_musl_pthread_exit_finish(struct __pthread *self, void *result);

__asm__(
    ".text\n"
    ".global oa_musl_pthread_exit_on_stack\n"
    ".type oa_musl_pthread_exit_on_stack, %function\n"
    "oa_musl_pthread_exit_on_stack:\n"
    "    adrp x2, oa_musl_pthread_exit_stack\n"
    "    add x2, x2, :lo12:oa_musl_pthread_exit_stack\n"
    "    add x2, x2, #1024\n"
    "    and x2, x2, #-16\n"
    "    mov sp, x2\n"
    "    b oa_musl_pthread_exit_finish\n"
);

extern void oa_musl_pthread_exit_on_stack(struct __pthread *self, void *result)
    __attribute__((noreturn));

static struct __pthread *oa_musl_tp(void) {
    unsigned long tp = 0;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(tp));
    /* Main TCB lives in the data region; pthread TCBs live in mmap. */
    if (tp < 0x48000000UL || tp >= 0x5C000000UL) {
        return 0;
    }
    return (struct __pthread *)tp;
}

int *__oa_musl_errno_slot(void) {
    if (!__atomic_load_n(&g_threads_ready, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    struct __pthread *self = oa_musl_tp();
    return self ? &self->errno_val : 0;
}

static struct __pthread *oa_pthread_current(void) {
    struct __pthread *self = oa_musl_tp();
    if (self) {
        return self;
    }
    if (!__atomic_load_n(&g_main_ready, __ATOMIC_ACQUIRE)) {
        memset(&g_main_thread, 0, sizeof(g_main_thread));
        g_main_thread.tid = (int)oa_gettid();
        if (g_main_thread.tid <= 0) {
            g_main_thread.tid = (int)oa_getpid();
        }
        if (g_main_thread.tid <= 0) {
            g_main_thread.tid = 1;
        }
        g_main_thread.detached = 1;
        __atomic_store_n(&g_main_ready, 1, __ATOMIC_RELEASE);
        if (oa_set_tls((unsigned long)&g_main_thread) == 0) {
            __atomic_store_n(&g_threads_ready, 1, __ATOMIC_RELEASE);
        }
    }
    return &g_main_thread;
}

static void oa_pthread_run_dtors(struct __pthread *self) {
    for (int pass = 0; pass < 4; pass++) {
        int ran = 0;
        for (int i = 0; i < OA_PTHREAD_KEYS; i++) {
            void *value = self->tsd[i];
            if (value && g_key_used[i] && g_key_dtor[i]) {
                self->tsd[i] = 0;
                g_key_dtor[i](value);
                ran = 1;
            }
        }
        if (!ran) {
            break;
        }
    }
}

__attribute__((noreturn, noinline, visibility("hidden")))
void oa_musl_pthread_exit_finish(struct __pthread *self, void *result) {
    self->result = result;
    oa_pthread_run_dtors(self);
    int detached = __atomic_load_n(&self->detached, __ATOMIC_ACQUIRE);
    void *stack_base = self->stack_base;
    unsigned long stack_size = self->stack_size;
    __atomic_store_n(&self->state, 1, __ATOMIC_RELEASE);
    (void)oa_futex_wake((void *)&self->state, INT_MAX);
    if (detached && stack_base && stack_size) {
        (void)oa_munmap(stack_base, stack_size);
    }
    for (;;) {
        (void)oa_exit(0);
    }
}

_Noreturn void pthread_exit(void *result) {
    struct __pthread *self = oa_pthread_current();
    oa_musl_pthread_exit_on_stack(self, result);
}

static void oa_pthread_entry(void *arg) {
    struct __pthread *self = (struct __pthread *)arg;
    self->tid = (int)oa_gettid();
    void *result = self->start_routine(self->arg);
    pthread_exit(result);
}

pthread_t pthread_self(void) {
    return oa_pthread_current();
}

int pthread_create(pthread_t *res, const pthread_attr_t *attrp,
                   void *(*entry)(void *), void *arg) {
    if (!res || !entry) {
        return EINVAL;
    }
    (void)oa_pthread_current();
    unsigned long stack_size = attrp ? OA_ATTR_STACKSIZE(attrp)
                                     : OA_PTHREAD_DEFAULT_STACK;
    int detached = attrp ? (OA_ATTR_DETACH(attrp) != 0) : 0;
    if (stack_size < 8192UL) {
        stack_size = OA_PTHREAD_DEFAULT_STACK;
    }
    stack_size = (stack_size + 4095UL) & ~4095UL;
    if (stack_size < sizeof(struct __pthread) + 4096UL) {
        stack_size = (sizeof(struct __pthread) + 4096UL + 4095UL) &
                     ~4095UL;
    }
    long base = oa_mmap(stack_size);
    if (base <= 0) {
        return (base == -95 || base == -38) ? ENOSYS : ENOMEM;
    }
    unsigned long top = ((unsigned long)base + stack_size) & ~15UL;
    unsigned long tcb_addr =
        (top - sizeof(struct __pthread)) & ~15UL;
    struct __pthread *t = (struct __pthread *)tcb_addr;
    memset(t, 0, sizeof(*t));
    t->detached = detached;
    t->start_routine = entry;
    t->arg = arg;
    t->stack_base = (void *)base;
    t->stack_size = stack_size;
    __atomic_store_n(&libc.need_locks, 1, __ATOMIC_RELEASE);
    long tid = oa_clone(OA_CLONE_DETACHED, oa_pthread_entry, t,
                        (void *)tcb_addr, tcb_addr);
    if (tid <= 0) {
        if (tid == -95 || tid == -38 || tid == -22) {
            __atomic_store_n(&libc.need_locks, 0, __ATOMIC_RELEASE);
        }
        (void)oa_munmap((void *)base, stack_size);
        return (tid == -95 || tid == -38) ? ENOSYS : EAGAIN;
    }
    *res = t;
    return 0;
}

int pthread_join(pthread_t t, void **res) {
    if (!t) {
        return EINVAL;
    }
    if (t == oa_pthread_current()) {
        return EDEADLK;
    }
    if (__atomic_load_n(&t->detached, __ATOMIC_ACQUIRE)) {
        return EINVAL;
    }
    for (;;) {
        int state = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
        if (state) {
            break;
        }
        (void)oa_futex_wait((void *)&t->state, 0);
    }
    if (res) {
        *res = t->result;
    }
    void *stack_base = t->stack_base;
    unsigned long stack_size = t->stack_size;
    (void)oa_munmap(stack_base, stack_size);
    return 0;
}

int pthread_detach(pthread_t t) {
    if (!t) {
        return EINVAL;
    }
    __atomic_store_n(&t->detached, 1, __ATOMIC_RELEASE);
    return 0;
}

/* ---- attributes --------------------------------------------------------- */
int pthread_attr_init(pthread_attr_t *a) {
    if (!a) {
        return EINVAL;
    }
    memset(a, 0, sizeof(*a));
    OA_ATTR_STACKSIZE(a) = OA_PTHREAD_DEFAULT_STACK;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *a) {
    (void)a;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *a, int state) {
    if (!a || (state != PTHREAD_CREATE_JOINABLE &&
               state != PTHREAD_CREATE_DETACHED)) {
        return EINVAL;
    }
    OA_ATTR_DETACH(a) = (unsigned long)state;
    return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *a, int *state) {
    if (!a || !state) {
        return EINVAL;
    }
    *state = (int)OA_ATTR_DETACH(a);
    return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *a, size_t size) {
    if (!a || size < 4096) {
        return EINVAL;
    }
    OA_ATTR_STACKSIZE(a) = size;
    return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *a, size_t *size) {
    if (!a || !size) {
        return EINVAL;
    }
    *size = OA_ATTR_STACKSIZE(a);
    return 0;
}

int pthread_attr_getguardsize(const pthread_attr_t *a, size_t *size) {
    if (!a || !size) {
        return EINVAL;
    }
    *size = a->__u.__s[2];
    return 0;
}

int pthread_attr_setguardsize(pthread_attr_t *a, size_t size) {
    if (!a) {
        return EINVAL;
    }
    a->__u.__s[2] = size;
    return 0;
}

int pthread_attr_setstack(pthread_attr_t *a, void *addr, size_t size) {
    (void)a;
    (void)addr;
    (void)size;
    return ENOTSUP;
}

int pthread_attr_getstack(const pthread_attr_t *a, void **addr, size_t *size) {
    (void)a;
    (void)addr;
    (void)size;
    return ENOTSUP;
}

int pthread_attr_setscope(pthread_attr_t *a, int scope) {
    if (!a || scope != PTHREAD_SCOPE_SYSTEM) {
        return EINVAL;
    }
    return 0;
}

int pthread_attr_getscope(const pthread_attr_t *a, int *scope) {
    if (!a || !scope) {
        return EINVAL;
    }
    *scope = PTHREAD_SCOPE_SYSTEM;
    return 0;
}

/* ---- mutex -------------------------------------------------------------- */
typedef struct {
    volatile int lock;
    volatile int waiters;
    int type;
    int owner;
    int count;
} oa_mutex_t;

_Static_assert(sizeof(oa_mutex_t) <= sizeof(pthread_mutex_t),
               "pthread_mutex_t too small");

int pthread_mutexattr_init(pthread_mutexattr_t *a) {
    if (!a) {
        return EINVAL;
    }
    a->__attr = 0;
    return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *a) {
    (void)a;
    return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type) {
    if (!a || type < PTHREAD_MUTEX_NORMAL ||
        type > PTHREAD_MUTEX_ERRORCHECK) {
        return EINVAL;
    }
    a->__attr = (unsigned)type;
    return 0;
}

int pthread_mutexattr_gettype(const pthread_mutexattr_t *a, int *type) {
    if (!a || !type) {
        return EINVAL;
    }
    *type = (int)(a->__attr & 3U);
    return 0;
}

int pthread_mutexattr_setpshared(pthread_mutexattr_t *a, int pshared) {
    if (!a || (pshared != PTHREAD_PROCESS_PRIVATE &&
               pshared != PTHREAD_PROCESS_SHARED)) {
        return EINVAL;
    }
    if (pshared) {
        a->__attr |= 0x80000000U;
    } else {
        a->__attr &= ~0x80000000U;
    }
    return 0;
}

int pthread_mutexattr_getpshared(const pthread_mutexattr_t *a, int *pshared) {
    if (!a || !pshared) {
        return EINVAL;
    }
    *pshared = (a->__attr & 0x80000000U) ? PTHREAD_PROCESS_SHARED
                                         : PTHREAD_PROCESS_PRIVATE;
    return 0;
}

int pthread_mutexattr_setrobust(pthread_mutexattr_t *a, int robust) {
    if (!a || (robust != PTHREAD_MUTEX_STALLED &&
               robust != PTHREAD_MUTEX_ROBUST)) {
        return EINVAL;
    }
    if (robust == PTHREAD_MUTEX_ROBUST) {
        a->__attr |= 0x40000000U;
    } else {
        a->__attr &= ~0x40000000U;
    }
    return 0;
}

int pthread_mutexattr_getrobust(const pthread_mutexattr_t *a, int *robust) {
    if (!a || !robust) {
        return EINVAL;
    }
    *robust = (a->__attr & 0x40000000U) ? PTHREAD_MUTEX_ROBUST
                                        : PTHREAD_MUTEX_STALLED;
    return 0;
}

int pthread_mutexattr_setprotocol(pthread_mutexattr_t *a, int protocol) {
    if (!a || protocol != PTHREAD_PRIO_NONE) {
        return EINVAL;
    }
    a->__attr &= ~(3U << 28);
    return 0;
}

int pthread_mutexattr_getprotocol(const pthread_mutexattr_t *a,
                                  int *protocol) {
    if (!a || !protocol) {
        return EINVAL;
    }
    *protocol = PTHREAD_PRIO_NONE;
    return 0;
}

int pthread_mutex_getprioceiling(const pthread_mutex_t *m, int *ceiling) {
    (void)m;
    if (!ceiling) {
        return EINVAL;
    }
    *ceiling = 0;
    return 0;
}

int pthread_mutex_setprioceiling(pthread_mutex_t *m, int ceiling,
                                 int *old) {
    (void)m;
    if (old) {
        *old = 0;
    }
    (void)ceiling;
    return 0;
}

int pthread_mutex_init(pthread_mutex_t *mp, const pthread_mutexattr_t *attr) {
    if (!mp) {
        return EINVAL;
    }
    memset(mp, 0, sizeof(*mp));
    if (attr) {
        ((oa_mutex_t *)mp)->type = (int)(attr->__attr & 3U);
    }
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mp) {
    (void)mp;
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *mp) {
    if (!mp) {
        return EINVAL;
    }
    oa_mutex_t *m = (oa_mutex_t *)mp;
    int tid = oa_pthread_current()->tid;
    int owner = __atomic_load_n(&m->owner, __ATOMIC_RELAXED);
    if (owner == tid) {
        if (m->type == PTHREAD_MUTEX_RECURSIVE) {
            m->count++;
            return 0;
        }
        return EBUSY;
    }
    int expected = 0;
    if (!__atomic_compare_exchange_n(&m->lock, &expected, 1, 0,
                                     __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED)) {
        return EBUSY;
    }
    __atomic_store_n(&m->owner, tid, __ATOMIC_RELAXED);
    m->count = 1;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mp) {
    if (!mp) {
        return EINVAL;
    }
    oa_mutex_t *m = (oa_mutex_t *)mp;
    int tid = oa_pthread_current()->tid;
    int owner = __atomic_load_n(&m->owner, __ATOMIC_RELAXED);
    if (owner == tid) {
        if (m->type == PTHREAD_MUTEX_RECURSIVE) {
            m->count++;
            return 0;
        }
        if (m->type == PTHREAD_MUTEX_ERRORCHECK) {
            return EDEADLK;
        }
    }
    for (;;) {
        int expected = 0;
        if (__atomic_compare_exchange_n(&m->lock, &expected, 1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
            __atomic_store_n(&m->owner, tid, __ATOMIC_RELAXED);
            m->count = 1;
            return 0;
        }
        __atomic_fetch_add(&m->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait((void *)&m->lock, (unsigned int)expected);
        __atomic_fetch_sub(&m->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int pthread_mutex_timedlock(pthread_mutex_t *mp,
                            const struct timespec *ts) {
    if (!mp) {
        return EINVAL;
    }
    if (!ts) {
        return pthread_mutex_lock(mp);
    }
    if (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    oa_mutex_t *m = (oa_mutex_t *)mp;
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        return errno;
    }
    unsigned long long deadline =
        (unsigned long long)ts->tv_sec * 1000ULL +
        ((unsigned long long)ts->tv_nsec + 999999ULL) / 1000000ULL;
    for (;;) {
        int rc = pthread_mutex_trylock(mp);
        if (rc != EBUSY) {
            return rc;
        }
        if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
            return errno;
        }
        unsigned long long current =
            (unsigned long long)now.tv_sec * 1000ULL +
            ((unsigned long long)now.tv_nsec + 999999ULL) / 1000000ULL;
        if (current >= deadline) {
            return ETIMEDOUT;
        }
        unsigned long long remain = deadline - current;
        int lock_val = __atomic_load_n(&m->lock, __ATOMIC_RELAXED);
        __atomic_fetch_add(&m->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait_timeout((void *)&m->lock,
                                    (unsigned int)lock_val,
                                    (unsigned long)remain);
        __atomic_fetch_sub(&m->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int pthread_mutex_unlock(pthread_mutex_t *mp) {
    if (!mp) {
        return EINVAL;
    }
    oa_mutex_t *m = (oa_mutex_t *)mp;
    int tid = oa_pthread_current()->tid;
    if (m->type != PTHREAD_MUTEX_NORMAL) {
        if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) != tid) {
            return EPERM;
        }
        if (m->type == PTHREAD_MUTEX_RECURSIVE && m->count > 1) {
            m->count--;
            return 0;
        }
    }
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    m->count = 0;
    __atomic_store_n(&m->lock, 0, __ATOMIC_RELEASE);
    if (__atomic_load_n(&m->waiters, __ATOMIC_SEQ_CST) > 0) {
        (void)oa_futex_wake((void *)&m->lock, 1);
    }
    return 0;
}

int pthread_mutex_consistent(pthread_mutex_t *mp) {
    (void)mp;
    return 0;
}

/* ---- condition variables ------------------------------------------------ */
typedef struct {
    volatile int seq;
    volatile int waiters;
    int clock;
} oa_cond_t;

_Static_assert(sizeof(oa_cond_t) <= sizeof(pthread_cond_t),
               "pthread_cond_t too small");

int pthread_cond_init(pthread_cond_t *cp, const pthread_condattr_t *attr) {
    if (!cp) {
        return EINVAL;
    }
    memset(cp, 0, sizeof(*cp));
    if (attr) {
        ((oa_cond_t *)cp)->clock = (int)(attr->__attr & 0x7fffffffU);
    }
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cp) {
    (void)cp;
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cp, pthread_mutex_t *mp) {
    if (!cp || !mp) {
        return EINVAL;
    }
    oa_cond_t *c = (oa_cond_t *)cp;
    int seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&c->waiters, 1, __ATOMIC_SEQ_CST);
    int rc = pthread_mutex_unlock(mp);
    if (rc != 0) {
        __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
        return rc;
    }
    while (__atomic_load_n(&c->seq, __ATOMIC_ACQUIRE) == seq) {
        (void)oa_futex_wait((void *)&c->seq, (unsigned int)seq);
    }
    __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
    return pthread_mutex_lock(mp);
}

int pthread_cond_timedwait(pthread_cond_t *cp, pthread_mutex_t *mp,
                           const struct timespec *ts) {
    if (!cp || !mp) {
        return EINVAL;
    }
    if (!ts) {
        return pthread_cond_wait(cp, mp);
    }
    if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
        ts->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    oa_cond_t *c = (oa_cond_t *)cp;
    clockid_t clk = (clockid_t)c->clock;
    struct timespec now;
    if (clock_gettime(clk, &now) != 0) {
        return errno;
    }
    unsigned long long deadline =
        (unsigned long long)ts->tv_sec * 1000ULL +
        ((unsigned long long)ts->tv_nsec + 999999ULL) / 1000000ULL;
    unsigned long long current =
        (unsigned long long)now.tv_sec * 1000ULL +
        ((unsigned long long)now.tv_nsec + 999999ULL) / 1000000ULL;
    if (current >= deadline) {
        return ETIMEDOUT;
    }
    int seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    __atomic_fetch_add(&c->waiters, 1, __ATOMIC_SEQ_CST);
    int rc = pthread_mutex_unlock(mp);
    if (rc != 0) {
        __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
        return rc;
    }
    int timed_out = 0;
    for (;;) {
        if (__atomic_load_n(&c->seq, __ATOMIC_ACQUIRE) != seq) {
            break;
        }
        if (clock_gettime(clk, &now) != 0) {
            timed_out = 1;
            break;
        }
        current = (unsigned long long)now.tv_sec * 1000ULL +
                  ((unsigned long long)now.tv_nsec + 999999ULL) /
                      1000000ULL;
        if (current >= deadline) {
            timed_out = 1;
            break;
        }
        unsigned long long remain = deadline - current;
        (void)oa_futex_wait_timeout((void *)&c->seq,
                                    (unsigned int)seq,
                                    (unsigned long)remain);
    }
    __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
    int lock_rc = pthread_mutex_lock(mp);
    if (lock_rc != 0) {
        return lock_rc;
    }
    if (__atomic_load_n(&c->seq, __ATOMIC_ACQUIRE) != seq) {
        return 0;
    }
    return timed_out ? ETIMEDOUT : 0;
}

int pthread_cond_signal(pthread_cond_t *cp) {
    if (!cp) {
        return EINVAL;
    }
    oa_cond_t *c = (oa_cond_t *)cp;
    if (__atomic_load_n(&c->waiters, __ATOMIC_SEQ_CST) > 0) {
        __atomic_fetch_add(&c->seq, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wake((void *)&c->seq, 1);
    }
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cp) {
    if (!cp) {
        return EINVAL;
    }
    oa_cond_t *c = (oa_cond_t *)cp;
    __atomic_fetch_add(&c->seq, 1, __ATOMIC_SEQ_CST);
    (void)oa_futex_wake((void *)&c->seq, INT_MAX);
    return 0;
}

int pthread_condattr_init(pthread_condattr_t *a) {
    if (!a) {
        return EINVAL;
    }
    a->__attr = 0;
    return 0;
}

int pthread_condattr_destroy(pthread_condattr_t *a) {
    (void)a;
    return 0;
}

int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clk) {
    if (!a || (clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC)) {
        return EINVAL;
    }
    a->__attr = (a->__attr & 0x80000000U) | (unsigned)clk;
    return 0;
}

int pthread_condattr_getclock(const pthread_condattr_t *a, clockid_t *clk) {
    if (!a || !clk) {
        return EINVAL;
    }
    *clk = (clockid_t)(a->__attr & 0x7fffffffU);
    return 0;
}

int pthread_condattr_setpshared(pthread_condattr_t *a, int pshared) {
    if (!a || (pshared != PTHREAD_PROCESS_PRIVATE &&
               pshared != PTHREAD_PROCESS_SHARED)) {
        return EINVAL;
    }
    if (pshared) {
        a->__attr |= 0x80000000U;
    } else {
        a->__attr &= 0x7fffffffU;
    }
    return 0;
}

int pthread_condattr_getpshared(const pthread_condattr_t *a, int *pshared) {
    if (!a || !pshared) {
        return EINVAL;
    }
    *pshared = (a->__attr & 0x80000000U) ? PTHREAD_PROCESS_SHARED
                                         : PTHREAD_PROCESS_PRIVATE;
    return 0;
}

/* ---- read/write locks --------------------------------------------------- */
typedef struct {
    volatile int state; /* 0 unlocked, >0 reader count, -1 writer */
    volatile int waiters;
} oa_rwlock_t;

_Static_assert(sizeof(oa_rwlock_t) <= sizeof(pthread_rwlock_t),
               "pthread_rwlock_t too small");

static int oa_deadline_ms(const struct timespec *ts,
                          unsigned long long *deadline) {
    if (!ts || ts->tv_sec < 0 || ts->tv_nsec < 0 ||
        ts->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    *deadline = (unsigned long long)ts->tv_sec * 1000ULL +
                ((unsigned long long)ts->tv_nsec + 999999ULL) /
                    1000000ULL;
    return 0;
}

static int oa_now_ms(clockid_t clk, unsigned long long *now) {
    struct timespec ts;
    if (clock_gettime(clk, &ts) != 0) {
        return errno;
    }
    *now = (unsigned long long)ts.tv_sec * 1000ULL +
           ((unsigned long long)ts.tv_nsec + 999999ULL) / 1000000ULL;
    return 0;
}

int pthread_rwlockattr_init(pthread_rwlockattr_t *a) {
    if (!a) {
        return EINVAL;
    }
    a->__attr[0] = 0;
    a->__attr[1] = 0;
    return 0;
}

int pthread_rwlockattr_destroy(pthread_rwlockattr_t *a) {
    (void)a;
    return 0;
}

int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *a, int pshared) {
    if (!a || (pshared != PTHREAD_PROCESS_PRIVATE &&
               pshared != PTHREAD_PROCESS_SHARED)) {
        return EINVAL;
    }
    a->__attr[0] = (unsigned)pshared;
    return 0;
}

int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *a,
                                  int *pshared) {
    if (!a || !pshared) {
        return EINVAL;
    }
    *pshared = (int)a->__attr[0];
    return 0;
}

int pthread_rwlock_init(pthread_rwlock_t *rp,
                        const pthread_rwlockattr_t *attr) {
    (void)attr;
    if (!rp) {
        return EINVAL;
    }
    memset(rp, 0, sizeof(*rp));
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rp) {
    (void)rp;
    return 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *rp) {
    if (!rp) {
        return EINVAL;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    for (;;) {
        int s = __atomic_load_n(&r->state, __ATOMIC_RELAXED);
        if (s < 0) {
            return EBUSY;
        }
        if (__atomic_compare_exchange_n(&r->state, &s, s + 1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
            return 0;
        }
    }
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *rp) {
    if (!rp) {
        return EINVAL;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    int expected = 0;
    return __atomic_compare_exchange_n(&r->state, &expected, -1, 0,
                                       __ATOMIC_ACQUIRE,
                                       __ATOMIC_RELAXED)
               ? 0
               : EBUSY;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rp) {
    if (!rp) {
        return EINVAL;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    for (;;) {
        int s = __atomic_load_n(&r->state, __ATOMIC_RELAXED);
        if (s >= 0) {
            if (__atomic_compare_exchange_n(&r->state, &s, s + 1, 0,
                                            __ATOMIC_ACQUIRE,
                                            __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        __atomic_fetch_add(&r->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait((void *)&r->state, (unsigned int)s);
        __atomic_fetch_sub(&r->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rp) {
    if (!rp) {
        return EINVAL;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    for (;;) {
        int expected = 0;
        if (__atomic_compare_exchange_n(&r->state, &expected, -1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
            return 0;
        }
        __atomic_fetch_add(&r->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait((void *)&r->state, (unsigned int)expected);
        __atomic_fetch_sub(&r->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int pthread_rwlock_unlock(pthread_rwlock_t *rp) {
    if (!rp) {
        return EINVAL;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    int s = __atomic_load_n(&r->state, __ATOMIC_RELAXED);
    if (s == -1) {
        __atomic_store_n(&r->state, 0, __ATOMIC_RELEASE);
        if (__atomic_load_n(&r->waiters, __ATOMIC_SEQ_CST) > 0) {
            (void)oa_futex_wake((void *)&r->state, INT_MAX);
        }
        return 0;
    }
    if (s > 0) {
        int prev = __atomic_fetch_sub(&r->state, 1, __ATOMIC_RELEASE);
        if (prev == 1 &&
            __atomic_load_n(&r->waiters, __ATOMIC_SEQ_CST) > 0) {
            (void)oa_futex_wake((void *)&r->state, INT_MAX);
        }
        return 0;
    }
    return EPERM;
}

static int oa_rwlock_timedlock(pthread_rwlock_t *rp,
                               const struct timespec *ts, int write) {
    if (!rp) {
        return EINVAL;
    }
    if (!ts) {
        return write ? pthread_rwlock_wrlock(rp)
                     : pthread_rwlock_rdlock(rp);
    }
    unsigned long long deadline = 0;
    int rc = oa_deadline_ms(ts, &deadline);
    if (rc != 0) {
        return rc;
    }
    oa_rwlock_t *r = (oa_rwlock_t *)rp;
    for (;;) {
        rc = write ? pthread_rwlock_trywrlock(rp)
                   : pthread_rwlock_tryrdlock(rp);
        if (rc != EBUSY) {
            return rc;
        }
        unsigned long long now = 0;
        rc = oa_now_ms(CLOCK_REALTIME, &now);
        if (rc != 0) {
            return rc;
        }
        if (now >= deadline) {
            return ETIMEDOUT;
        }
        int s = __atomic_load_n(&r->state, __ATOMIC_RELAXED);
        __atomic_fetch_add(&r->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait_timeout((void *)&r->state,
                                    (unsigned int)s,
                                    (unsigned long)(deadline - now));
        __atomic_fetch_sub(&r->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int pthread_rwlock_timedrdlock(pthread_rwlock_t *rp,
                               const struct timespec *ts) {
    return oa_rwlock_timedlock(rp, ts, 0);
}

int pthread_rwlock_timedwrlock(pthread_rwlock_t *rp,
                               const struct timespec *ts) {
    return oa_rwlock_timedlock(rp, ts, 1);
}

/* ---- barriers and spinlocks -------------------------------------------- */
typedef struct {
    unsigned int count;
    volatile int arrived;
    volatile int generation;
} oa_barrier_t;

_Static_assert(sizeof(oa_barrier_t) <= sizeof(pthread_barrier_t),
               "pthread_barrier_t too small");

int pthread_barrierattr_init(pthread_barrierattr_t *a) {
    if (!a) {
        return EINVAL;
    }
    a->__attr = 0;
    return 0;
}

int pthread_barrierattr_destroy(pthread_barrierattr_t *a) {
    (void)a;
    return 0;
}

int pthread_barrierattr_setpshared(pthread_barrierattr_t *a, int pshared) {
    if (!a || (pshared != PTHREAD_PROCESS_PRIVATE &&
               pshared != PTHREAD_PROCESS_SHARED)) {
        return EINVAL;
    }
    a->__attr = (unsigned)pshared;
    return 0;
}

int pthread_barrierattr_getpshared(const pthread_barrierattr_t *a,
                                   int *pshared) {
    if (!a || !pshared) {
        return EINVAL;
    }
    *pshared = (int)a->__attr;
    return 0;
}

int pthread_barrier_init(pthread_barrier_t *bp,
                         const pthread_barrierattr_t *attr,
                         unsigned count) {
    (void)attr;
    if (!bp || count < 1) {
        return EINVAL;
    }
    memset(bp, 0, sizeof(*bp));
    ((oa_barrier_t *)bp)->count = count;
    return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *bp) {
    (void)bp;
    return 0;
}

int pthread_barrier_wait(pthread_barrier_t *bp) {
    if (!bp) {
        return EINVAL;
    }
    oa_barrier_t *b = (oa_barrier_t *)bp;
    int gen = __atomic_load_n(&b->generation, __ATOMIC_ACQUIRE);
    int arrived = __atomic_add_fetch(&b->arrived, 1, __ATOMIC_ACQ_REL);
    if ((unsigned int)arrived == b->count) {
        __atomic_store_n(&b->arrived, 0, __ATOMIC_RELAXED);
        __atomic_add_fetch(&b->generation, 1, __ATOMIC_RELEASE);
        (void)oa_futex_wake((void *)&b->generation, INT_MAX);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    while (__atomic_load_n(&b->generation, __ATOMIC_ACQUIRE) == gen) {
        (void)oa_futex_wait((void *)&b->generation, (unsigned int)gen);
    }
    return 0;
}

int pthread_spin_init(pthread_spinlock_t *s, int pshared) {
    (void)pshared;
    if (!s) {
        return EINVAL;
    }
    *s = 0;
    return 0;
}

int pthread_spin_destroy(pthread_spinlock_t *s) {
    (void)s;
    return 0;
}

int pthread_spin_lock(pthread_spinlock_t *s) {
    if (!s) {
        return EINVAL;
    }
    while (__atomic_exchange_n(s, 1, __ATOMIC_ACQUIRE) != 0) {
        while (__atomic_load_n(s, __ATOMIC_RELAXED) != 0) {
            __asm__ volatile("yield" ::: "memory");
        }
    }
    return 0;
}

int pthread_spin_trylock(pthread_spinlock_t *s) {
    if (!s) {
        return EINVAL;
    }
    int expected = 0;
    return __atomic_compare_exchange_n(s, &expected, 1, 0,
                                       __ATOMIC_ACQUIRE,
                                       __ATOMIC_RELAXED)
               ? 0
               : EBUSY;
}

int pthread_spin_unlock(pthread_spinlock_t *s) {
    if (!s) {
        return EINVAL;
    }
    __atomic_store_n(s, 0, __ATOMIC_RELEASE);
    return 0;
}

/* ---- once / TSD / cancellation stubs ------------------------------------ */
int pthread_once(pthread_once_t *once, void (*init)(void)) {
    if (!once || !init) {
        return EINVAL;
    }
    int value = __atomic_load_n(once, __ATOMIC_ACQUIRE);
    if (value == 2) {
        return 0;
    }
    if (value == 0) {
        int expected = 0;
        if (__atomic_compare_exchange_n(once, &expected, 1, 0,
                                        __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE)) {
            init();
            __atomic_store_n(once, 2, __ATOMIC_RELEASE);
            (void)oa_futex_wake((void *)once, INT_MAX);
            return 0;
        }
    }
    while (__atomic_load_n(once, __ATOMIC_ACQUIRE) != 2) {
        (void)oa_futex_wait((void *)once, 1);
    }
    return 0;
}

int pthread_key_create(pthread_key_t *key, void (*dtor)(void *)) {
    if (!key) {
        return EINVAL;
    }
    for (int i = 0; i < OA_PTHREAD_KEYS; i++) {
        if (!g_key_used[i]) {
            g_key_used[i] = 1;
            g_key_dtor[i] = dtor;
            *key = (pthread_key_t)i;
            return 0;
        }
    }
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
    if (key >= OA_PTHREAD_KEYS || !g_key_used[key]) {
        return EINVAL;
    }
    g_key_used[key] = 0;
    g_key_dtor[key] = 0;
    return 0;
}

void *pthread_getspecific(pthread_key_t key) {
    if (key >= OA_PTHREAD_KEYS) {
        return 0;
    }
    return oa_pthread_current()->tsd[key];
}

int pthread_setspecific(pthread_key_t key, const void *value) {
    if (key >= OA_PTHREAD_KEYS || !g_key_used[key]) {
        return EINVAL;
    }
    oa_pthread_current()->tsd[key] = (void *)value;
    return 0;
}

int pthread_setcancelstate(int state, int *oldstate) {
    (void)state;
    if (oldstate) {
        *oldstate = 0;
    }
    return 0;
}

int pthread_setcanceltype(int type, int *oldtype) {
    (void)type;
    if (oldtype) {
        *oldtype = 0;
    }
    return 0;
}

void pthread_testcancel(void) {
}

int pthread_cancel(pthread_t t) {
    (void)t;
    return ENOSYS;
}
