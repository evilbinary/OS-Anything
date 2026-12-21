/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * musl pthread/C11 threads/POSIX semaphore tests, run from musl-posix-test
 * when the underlying libuser backend provides thread support.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

static void timespec_add_ms(struct timespec *ts, long ms) {
    ts->tv_nsec += (ms % 1000) * 1000000L;
    ts->tv_sec += ms / 1000;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000L;
    }
}

static long long timespec_to_ms(const struct timespec *ts) {
    return (long long)ts->tv_sec * 1000LL + ts->tv_nsec / 1000000L;
}

static void *worker_result(void *arg) {
    uintptr_t value = (uintptr_t)arg;
    char *p = malloc(64);
    if (!p) {
        return 0;
    }
    p[0] = 1;
    p[63] = 2;
    int ok = (p[0] == 1 && p[63] == 2);
    free(p);
    return ok ? (void *)(value * 10 + 1) : 0;
}

static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_counter;

static void *counter_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 2000; i++) {
        pthread_mutex_lock(&g_mutex);
        g_counter++;
        pthread_mutex_unlock(&g_mutex);
    }
    return (void *)0;
}

static pthread_mutex_t g_cond_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static int g_cond_ready;

static void *cond_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_cond_mutex);
    g_cond_ready = 1;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_cond_mutex);
    return (void *)(uintptr_t)0x55;
}

static void *timed_cond_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_cond_mutex);
    g_cond_ready = 2;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_cond_mutex);
    return (void *)(uintptr_t)0x66;
}

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int g_once_count;

static void once_init(void) {
    g_once_count++;
}

static void *once_worker(void *arg) {
    (void)arg;
    pthread_once(&g_once, once_init);
    return 0;
}

static pthread_rwlock_t g_rwlock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_barrier_t g_barrier;
static pthread_spinlock_t g_spin;

static void *barrier_worker(void *arg) {
    (void)arg;
    int rc = pthread_barrier_wait(&g_barrier);
    return (void *)(uintptr_t)(rc == PTHREAD_BARRIER_SERIAL_THREAD ? 2 : 1);
}

static int c11_worker_fn(void *arg) {
    return (int)(intptr_t)arg + 1;
}

static sem_t g_sem;

static void *sem_worker(void *arg) {
    (void)arg;
    sem_post(&g_sem);
    sem_post(&g_sem);
    return 0;
}

static pthread_key_t g_key;
static int g_tls_worker_errno;
static int g_tls_worker_tid;

static void *quick_worker(void *arg) {
    return arg;
}

static pthread_mutex_t g_detach_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_detach_cond = PTHREAD_COND_INITIALIZER;
static int g_detach_done;

static void *detached_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_detach_mutex);
    g_detach_done = 1;
    pthread_cond_signal(&g_detach_cond);
    pthread_mutex_unlock(&g_detach_mutex);
    return (void *)(uintptr_t)0x77;
}

static void *tls_worker(void *arg) {
    (void)arg;
    pthread_setspecific(g_key, (void *)(uintptr_t)0x2222);
    errno = 77;
    g_tls_worker_errno = errno;
    g_tls_worker_tid = (int)gettid();
    if ((uintptr_t)pthread_getspecific(g_key) != 0x2222) {
        return (void *)(uintptr_t)1;
    }
    if (g_tls_worker_errno != 77) {
        return (void *)(uintptr_t)2;
    }
    return (void *)0;
}

static void *probe_worker(void *arg) {
    return arg;
}

void musl_run_pthread_tests(void) {
    pthread_t probe;
    void *probe_res = 0;
    if (pthread_create(&probe, NULL, probe_worker, (void *)(uintptr_t)1) != 0) {
        printf("[musl-pthread-test] skipped (no thread support)\n");
        return;
    }
    (void)pthread_join(probe, &probe_res);
    printf("[musl-pthread-test] start\n");

    pthread_t th;
    void *res = 0;
    int rc = pthread_create(&th, NULL, worker_result, (void *)(uintptr_t)3);
    int jrc = rc == 0 ? pthread_join(th, &res) : -1;
    int create_ok = (rc == 0 && jrc == 0 && (uintptr_t)res == 31);
    printf("[musl-pthread-test] create/join %s\n",
           create_ok ? "ok" : "fail");

    int reclaim_ok = 1;
    for (int i = 0; i < 230; i++) {
        pthread_t rt;
        void *rr = 0;
        if (pthread_create(&rt, NULL, quick_worker,
                           (void *)(uintptr_t)(i + 1)) != 0 ||
            pthread_join(rt, &rr) != 0 ||
            rr != (void *)(uintptr_t)(i + 1)) {
            reclaim_ok = 0;
            break;
        }
    }
    printf("[musl-pthread-test] reclaim %s\n", reclaim_ok ? "ok" : "fail");

    int heap_ok = 1;
    void *chunks[64];
    for (int i = 0; i < 64; i++) {
        chunks[i] = malloc(2048);
        if (!chunks[i]) {
            heap_ok = 0;
            break;
        }
        ((unsigned char *)chunks[i])[0] = (unsigned char)i;
        ((unsigned char *)chunks[i])[2047] = (unsigned char)(i ^ 0x5a);
    }
    if (heap_ok) {
        for (int i = 0; i < 64; i++) {
            unsigned char *p = (unsigned char *)chunks[i];
            if (p[0] != (unsigned char)i ||
                p[2047] != (unsigned char)(i ^ 0x5a)) {
                heap_ok = 0;
                break;
            }
        }
    }
    for (int i = 0; i < 64; i++) {
        if (chunks[i]) {
            free(chunks[i]);
        }
    }
    printf("[musl-pthread-test] heap %s\n", heap_ok ? "ok" : "fail");

    pthread_attr_t detached_attr;
    pthread_attr_init(&detached_attr);
    pthread_attr_setdetachstate(&detached_attr, PTHREAD_CREATE_DETACHED);
    pthread_t detached_thread;
    int drc = pthread_create(&detached_thread, &detached_attr,
                             detached_worker, 0);
    int detach_ok = 0;
    if (drc == 0) {
        pthread_mutex_lock(&g_detach_mutex);
        while (!g_detach_done) {
            pthread_cond_wait(&g_detach_cond, &g_detach_mutex);
        }
        pthread_mutex_unlock(&g_detach_mutex);
        detach_ok = 1;
    }
    printf("[musl-pthread-test] detach %s\n", detach_ok ? "ok" : "fail");

    pthread_t t1;
    pthread_t t2;
    int c1 = pthread_create(&t1, NULL, counter_worker, 0);
    int c2 = pthread_create(&t2, NULL, counter_worker, 0);
    if (c1 == 0) {
        (void)pthread_join(t1, 0);
    }
    if (c2 == 0) {
        (void)pthread_join(t2, 0);
    }
    int mutex_ok = (c1 == 0 && c2 == 0 && g_counter == 4000);
    printf("[musl-pthread-test] mutex %s\n", mutex_ok ? "ok" : "fail");

    int c3 = pthread_create(&th, NULL, cond_worker, 0);
    int cond_ok = 0;
    if (c3 == 0) {
        pthread_mutex_lock(&g_cond_mutex);
        while (!g_cond_ready) {
            pthread_cond_wait(&g_cond, &g_cond_mutex);
        }
        pthread_mutex_unlock(&g_cond_mutex);
        void *cond_res = 0;
        int cj = pthread_join(th, &cond_res);
        cond_ok = (cj == 0 && (uintptr_t)cond_res == 0x55);
    }
    printf("[musl-pthread-test] cond %s\n", cond_ok ? "ok" : "fail");

    struct timespec ts1;
    struct timespec ts2;
    int time_ok = 0;
    if (clock_gettime(CLOCK_MONOTONIC, &ts1) == 0) {
        struct timespec req;
        req.tv_sec = 0;
        req.tv_nsec = 250000000L;
        if (nanosleep(&req, 0) == 0 &&
            clock_gettime(CLOCK_MONOTONIC, &ts2) == 0 &&
            timespec_to_ms(&ts2) >= timespec_to_ms(&ts1) + 200) {
            time_ok = 1;
        }
    }
    printf("[musl-pthread-test] time %s\n", time_ok ? "ok" : "fail");

    int timedwait_ok = 0;
    pthread_mutex_lock(&g_cond_mutex);
    struct timespec timeout_ts;
    clock_gettime(CLOCK_REALTIME, &timeout_ts);
    timespec_add_ms(&timeout_ts, 50);
    int tw_rc = pthread_cond_timedwait(&g_cond, &g_cond_mutex, &timeout_ts);
    pthread_mutex_unlock(&g_cond_mutex);
    timedwait_ok = (tw_rc == ETIMEDOUT);
    printf("[musl-pthread-test] timedwait %s\n",
           timedwait_ok ? "ok" : "fail");

    int timedwait_signal_ok = 0;
    g_cond_ready = 0;
    int tws_create = pthread_create(&th, NULL, timed_cond_worker, 0);
    if (tws_create == 0) {
        pthread_mutex_lock(&g_cond_mutex);
        clock_gettime(CLOCK_REALTIME, &timeout_ts);
        timespec_add_ms(&timeout_ts, 2000);
        while (!g_cond_ready) {
            int r = pthread_cond_timedwait(&g_cond, &g_cond_mutex,
                                           &timeout_ts);
            if (r == ETIMEDOUT || r != 0) {
                break;
            }
        }
        pthread_mutex_unlock(&g_cond_mutex);
        void *tws_res = 0;
        int tws_join = pthread_join(th, &tws_res);
        timedwait_signal_ok = (tws_join == 0 && g_cond_ready == 2 &&
                               (uintptr_t)tws_res == 0x66);
    }
    printf("[musl-pthread-test] timedwait-signal %s\n",
           timedwait_signal_ok ? "ok" : "fail");

    int timedlock_ok = 0;
    pthread_mutex_t timed_mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&timed_mutex);
    clock_gettime(CLOCK_REALTIME, &timeout_ts);
    timespec_add_ms(&timeout_ts, 50);
    int tl_rc = pthread_mutex_timedlock(&timed_mutex, &timeout_ts);
    pthread_mutex_unlock(&timed_mutex);
    timedlock_ok = (tl_rc == ETIMEDOUT);
    printf("[musl-pthread-test] timedlock %s\n",
           timedlock_ok ? "ok" : "fail");

    int rw_ok = (pthread_rwlock_rdlock(&g_rwlock) == 0 &&
                 pthread_rwlock_rdlock(&g_rwlock) == 0 &&
                 pthread_rwlock_unlock(&g_rwlock) == 0 &&
                 pthread_rwlock_unlock(&g_rwlock) == 0 &&
                 pthread_rwlock_wrlock(&g_rwlock) == 0 &&
                 pthread_rwlock_tryrdlock(&g_rwlock) == EBUSY &&
                 pthread_rwlock_unlock(&g_rwlock) == 0);
    printf("[musl-pthread-test] rwlock %s\n", rw_ok ? "ok" : "fail");

    int barrier_ok = 0;
    if (pthread_barrier_init(&g_barrier, NULL, 2) == 0) {
        int bc = pthread_create(&th, NULL, barrier_worker, 0);
        if (bc == 0) {
            int brc = pthread_barrier_wait(&g_barrier);
            void *bres = 0;
            int bj = pthread_join(th, &bres);
            int serial = (brc == PTHREAD_BARRIER_SERIAL_THREAD ? 1 : 0) +
                         ((uintptr_t)bres == 2 ? 1 : 0);
            barrier_ok = (bj == 0 &&
                          (brc == 0 ||
                           brc == PTHREAD_BARRIER_SERIAL_THREAD) &&
                          serial == 1);
        }
        pthread_barrier_destroy(&g_barrier);
    }
    printf("[musl-pthread-test] barrier %s\n", barrier_ok ? "ok" : "fail");

    int spin_ok = (pthread_spin_init(&g_spin, 0) == 0 &&
                   pthread_spin_lock(&g_spin) == 0 &&
                   pthread_spin_trylock(&g_spin) == EBUSY &&
                   pthread_spin_unlock(&g_spin) == 0 &&
                   pthread_spin_trylock(&g_spin) == 0 &&
                   pthread_spin_unlock(&g_spin) == 0);
    printf("[musl-pthread-test] spin %s\n", spin_ok ? "ok" : "fail");

    int once_ok = 0;
    pthread_once(&g_once, once_init);
    int once_c = pthread_create(&th, NULL, once_worker, 0);
    if (once_c == 0) {
        pthread_once(&g_once, once_init);
        void *once_res = 0;
        int once_j = pthread_join(th, &once_res);
        once_ok = (once_j == 0 && g_once_count == 1);
    }
    printf("[musl-pthread-test] once %s\n", once_ok ? "ok" : "fail");

    int krc = pthread_key_create(&g_key, 0);
    pthread_setspecific(g_key, (void *)(uintptr_t)0x1111);
    errno = 11;
    pthread_t tls_thread;
    int c4 = pthread_create(&tls_thread, NULL, tls_worker, 0);
    void *tls_res = 0;
    int tj = c4 == 0 ? pthread_join(tls_thread, &tls_res) : -1;
    int tls_ok = (krc == 0 && c4 == 0 && tj == 0 && tls_res == 0 &&
                  (uintptr_t)pthread_getspecific(g_key) == 0x1111 &&
                  errno == 11 && g_tls_worker_tid > 0 &&
                  g_tls_worker_tid != (int)gettid());
    printf("[musl-pthread-test] tls %s\n", tls_ok ? "ok" : "fail");

    int posix_ok = 0;
    void *map = mmap(NULL, 8192, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map != MAP_FAILED) {
        volatile unsigned char *mem = (volatile unsigned char *)map;
        mem[0] = 0x11;
        mem[8191] = 0x22;
        int prc = mprotect(map, 4096, PROT_READ);
        int mrc = munmap(map, 8192);
        posix_ok = (mem != 0 && prc == 0 && mrc == 0);
    }
    posix_ok = posix_ok && getpid() > 0 && gettid() > 0;
    printf("[musl-pthread-test] posix %s\n", posix_ok ? "ok" : "fail");

    int c11_ok = 0;
    thrd_t worker;
    int worker_result = 0;
    mtx_t c11_mtx;
    cnd_t c11_cnd;
    tss_t c11_tss;
    if (thrd_create(&worker, c11_worker_fn, (void *)(intptr_t)41) ==
            thrd_success &&
        thrd_join(worker, &worker_result) == thrd_success &&
        worker_result == 42 && thrd_equal(thrd_current(), thrd_current()) &&
        mtx_init(&c11_mtx, mtx_plain) == thrd_success &&
        mtx_lock(&c11_mtx) == thrd_success &&
        mtx_trylock(&c11_mtx) == thrd_busy &&
        mtx_unlock(&c11_mtx) == thrd_success &&
        cnd_init(&c11_cnd) == thrd_success &&
        tss_create(&c11_tss, 0) == thrd_success) {
        c11_ok = (tss_set(c11_tss, (void *)(uintptr_t)0x1234) ==
                      thrd_success &&
                  tss_get(c11_tss) == (void *)(uintptr_t)0x1234);
        tss_delete(c11_tss);
        cnd_destroy(&c11_cnd);
        mtx_destroy(&c11_mtx);
    }
    printf("[musl-pthread-test] c11 %s\n", c11_ok ? "ok" : "fail");

    int sem_ok = 0;
    if (sem_init(&g_sem, 0, 0) == 0) {
        pthread_t sem_thread;
        int sc = pthread_create(&sem_thread, NULL, sem_worker, 0);
        if (sc == 0) {
            int w1 = sem_wait(&g_sem);
            int w2 = sem_wait(&g_sem);
            int value = -1;
            int gv = sem_getvalue(&g_sem, &value);
            int j = pthread_join(sem_thread, 0);
            sem_ok = (w1 == 0 && w2 == 0 && gv == 0 && value == 0 &&
                      j == 0 && sem_trywait(&g_sem) == -1 &&
                      errno == EAGAIN);
        }
        sem_destroy(&g_sem);
    }
    printf("[musl-pthread-test] sem %s\n", sem_ok ? "ok" : "fail");

    printf("[musl-pthread-test] done\n");
}
