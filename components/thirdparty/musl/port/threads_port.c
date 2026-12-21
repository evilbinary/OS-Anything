/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * C11 <threads.h> / <semaphore.h> adapters on top of the musl pthread port.
 */

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <threads.h>
#include <time.h>

#include "libuser.h"

#ifndef SEM_VALUE_MAX
#define SEM_VALUE_MAX 0x7fffffffU
#endif

/* ---- C11 threads -------------------------------------------------------- */
int thrd_create(thrd_t *thr, thrd_start_t func, void *arg) {
    int rc = pthread_create((pthread_t *)thr, 0,
                            (void *(*)(void *))func, arg);
    if (rc == 0) {
        return thrd_success;
    }
    return (rc == EAGAIN || rc == ENOMEM) ? thrd_nomem : thrd_error;
}

int thrd_detach(thrd_t thr) {
    return pthread_detach((pthread_t)thr) == 0 ? thrd_success : thrd_error;
}

int thrd_join(thrd_t thr, int *res) {
    void *value = 0;
    int rc = pthread_join((pthread_t)thr, &value);
    if (rc != 0) {
        return thrd_error;
    }
    if (res) {
        *res = (int)(intptr_t)value;
    }
    return thrd_success;
}

_Noreturn void thrd_exit(int result) {
    pthread_exit((void *)(intptr_t)result);
}

int thrd_sleep(const struct timespec *req, struct timespec *rem) {
    if (nanosleep(req, rem) == 0) {
        return 0;
    }
    return errno == EINTR ? -1 : -2;
}

void thrd_yield(void) {
    sched_yield();
}

thrd_t thrd_current(void) {
    return (thrd_t)pthread_self();
}

void call_once(once_flag *flag, void (*func)(void)) {
    (void)pthread_once((pthread_once_t *)flag, func);
}

/* ---- C11 mutex / condition --------------------------------------------- */
_Static_assert(sizeof(mtx_t) == sizeof(pthread_mutex_t),
               "mtx_t must match pthread_mutex_t size");
_Static_assert(sizeof(cnd_t) == sizeof(pthread_cond_t),
               "cnd_t must match pthread_cond_t size");

int mtx_init(mtx_t *m, int type) {
    if (!m) {
        return thrd_error;
    }
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    if ((type & mtx_recursive) != 0) {
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    }
    int rc = pthread_mutex_init((pthread_mutex_t *)m, &attr);
    pthread_mutexattr_destroy(&attr);
    return rc == 0 ? thrd_success : thrd_error;
}

void mtx_destroy(mtx_t *m) {
    if (m) {
        (void)pthread_mutex_destroy((pthread_mutex_t *)m);
    }
}

int mtx_lock(mtx_t *m) {
    int rc = pthread_mutex_lock((pthread_mutex_t *)m);
    return rc == 0 ? thrd_success : thrd_error;
}

int mtx_trylock(mtx_t *m) {
    int rc = pthread_mutex_trylock((pthread_mutex_t *)m);
    if (rc == 0) {
        return thrd_success;
    }
    return rc == EBUSY ? thrd_busy : thrd_error;
}

int mtx_timedlock(mtx_t *m, const struct timespec *ts) {
    int rc = pthread_mutex_timedlock((pthread_mutex_t *)m, ts);
    if (rc == 0) {
        return thrd_success;
    }
    if (rc == ETIMEDOUT) {
        return thrd_timedout;
    }
    return rc == EBUSY ? thrd_busy : thrd_error;
}

int mtx_unlock(mtx_t *m) {
    return pthread_mutex_unlock((pthread_mutex_t *)m) == 0
               ? thrd_success
               : thrd_error;
}

int cnd_init(cnd_t *c) {
    if (!c) {
        return thrd_error;
    }
    return pthread_cond_init((pthread_cond_t *)c, 0) == 0
               ? thrd_success
               : thrd_error;
}

void cnd_destroy(cnd_t *c) {
    if (c) {
        (void)pthread_cond_destroy((pthread_cond_t *)c);
    }
}

int cnd_signal(cnd_t *c) {
    return pthread_cond_signal((pthread_cond_t *)c) == 0
               ? thrd_success
               : thrd_error;
}

int cnd_broadcast(cnd_t *c) {
    return pthread_cond_broadcast((pthread_cond_t *)c) == 0
               ? thrd_success
               : thrd_error;
}

int cnd_wait(cnd_t *c, mtx_t *m) {
    return pthread_cond_wait((pthread_cond_t *)c, (pthread_mutex_t *)m) == 0
               ? thrd_success
               : thrd_error;
}

int cnd_timedwait(cnd_t *c, mtx_t *m, const struct timespec *ts) {
    int rc = pthread_cond_timedwait((pthread_cond_t *)c,
                                    (pthread_mutex_t *)m, ts);
    if (rc == 0) {
        return thrd_success;
    }
    return rc == ETIMEDOUT ? thrd_timedout : thrd_error;
}

/* ---- thread-specific storage ------------------------------------------- */
int tss_create(tss_t *key, tss_dtor_t dtor) {
    if (!key) {
        return thrd_error;
    }
    return pthread_key_create((pthread_key_t *)key, dtor) == 0
               ? thrd_success
               : thrd_error;
}

void tss_delete(tss_t key) {
    (void)pthread_key_delete((pthread_key_t)key);
}

int tss_set(tss_t key, void *value) {
    return pthread_setspecific((pthread_key_t)key, value) == 0
               ? thrd_success
               : thrd_error;
}

void *tss_get(tss_t key) {
    return pthread_getspecific((pthread_key_t)key);
}

/* ---- POSIX unnamed semaphores ------------------------------------------ */
typedef struct {
    volatile int count;
    volatile int waiters;
} oa_sem_t;

_Static_assert(sizeof(oa_sem_t) <= sizeof(sem_t),
               "sem_t too small");

static int oa_sem_trywait(oa_sem_t *s) {
    for (;;) {
        int value = __atomic_load_n(&s->count, __ATOMIC_ACQUIRE);
        if (value <= 0) {
            errno = EAGAIN;
            return -1;
        }
        if (__atomic_compare_exchange_n(&s->count, &value, value - 1, 0,
                                        __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED)) {
            return 0;
        }
    }
}

int sem_init(sem_t *sem, int pshared, unsigned value) {
    (void)pshared;
    if (!sem || value > SEM_VALUE_MAX) {
        errno = EINVAL;
        return -1;
    }
    oa_sem_t *s = (oa_sem_t *)sem;
    s->count = (int)value;
    s->waiters = 0;
    return 0;
}

int sem_destroy(sem_t *sem) {
    (void)sem;
    return 0;
}

int sem_getvalue(sem_t *sem, int *value) {
    if (!sem || !value) {
        errno = EINVAL;
        return -1;
    }
    *value = __atomic_load_n(&((oa_sem_t *)sem)->count, __ATOMIC_ACQUIRE);
    return 0;
}

int sem_post(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    oa_sem_t *s = (oa_sem_t *)sem;
    int old = __atomic_fetch_add(&s->count, 1, __ATOMIC_ACQ_REL);
    if (old < 0 || (unsigned)old >= SEM_VALUE_MAX) {
        __atomic_fetch_sub(&s->count, 1, __ATOMIC_RELAXED);
        errno = EOVERFLOW;
        return -1;
    }
    if (__atomic_load_n(&s->waiters, __ATOMIC_SEQ_CST) > 0) {
        (void)oa_futex_wake((void *)&s->count, 1);
    }
    return 0;
}

int sem_trywait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    return oa_sem_trywait((oa_sem_t *)sem);
}

int sem_wait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    oa_sem_t *s = (oa_sem_t *)sem;
    for (;;) {
        if (oa_sem_trywait(s) == 0) {
            return 0;
        }
        __atomic_fetch_add(&s->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait((void *)&s->count, 0);
        __atomic_fetch_sub(&s->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

int sem_timedwait(sem_t *sem, const struct timespec *ts) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (!ts) {
        return sem_wait(sem);
    }
    if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
        ts->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -1;
    }
    unsigned long long deadline =
        (unsigned long long)ts->tv_sec * 1000ULL +
        ((unsigned long long)ts->tv_nsec + 999999ULL) / 1000000ULL;
    oa_sem_t *s = (oa_sem_t *)sem;
    for (;;) {
        if (oa_sem_trywait(s) == 0) {
            return 0;
        }
        struct timespec now;
        if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
            return -1;
        }
        unsigned long long current =
            (unsigned long long)now.tv_sec * 1000ULL +
            ((unsigned long long)now.tv_nsec + 999999ULL) / 1000000ULL;
        if (current >= deadline) {
            errno = ETIMEDOUT;
            return -1;
        }
        unsigned long long remain = deadline - current;
        __atomic_fetch_add(&s->waiters, 1, __ATOMIC_SEQ_CST);
        (void)oa_futex_wait_timeout((void *)&s->count, 0,
                                    (unsigned long)remain);
        __atomic_fetch_sub(&s->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

sem_t *sem_open(const char *name, int flags, ...) {
    (void)name;
    (void)flags;
    errno = ENOSYS;
    return SEM_FAILED;
}

int sem_close(sem_t *sem) {
    (void)sem;
    return 0;
}

int sem_unlink(const char *name) {
    (void)name;
    errno = ENOSYS;
    return -1;
}
