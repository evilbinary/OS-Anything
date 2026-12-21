/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Minimal musl pthread smoke test for the monolithic EL0 port.
 */

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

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

static pthread_key_t g_key;
static int g_tls_worker_errno;

static void *tls_worker(void *arg) {
    (void)arg;
    pthread_setspecific(g_key, (void *)(uintptr_t)0x2222);
    errno = 77;
    g_tls_worker_errno = errno;
    if ((uintptr_t)pthread_getspecific(g_key) != 0x2222) {
        return (void *)(uintptr_t)1;
    }
    if (g_tls_worker_errno != 77) {
        return (void *)(uintptr_t)2;
    }
    return (void *)0;
}

int main(void) {
    printf("[musl-pthread-test] start\n");

    pthread_t th;
    void *res = 0;
    int rc = pthread_create(&th, NULL, worker_result, (void *)(uintptr_t)3);
    int jrc = rc == 0 ? pthread_join(th, &res) : -1;
    int create_ok = (rc == 0 && jrc == 0 && (uintptr_t)res == 31);
    printf("[musl-pthread-test] create/join %s\n",
           create_ok ? "ok" : "fail");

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

    int krc = pthread_key_create(&g_key, 0);
    pthread_setspecific(g_key, (void *)(uintptr_t)0x1111);
    errno = 11;
    pthread_t tls_thread;
    int c4 = pthread_create(&tls_thread, NULL, tls_worker, 0);
    void *tls_res = 0;
    int tj = c4 == 0 ? pthread_join(tls_thread, &tls_res) : -1;
    int tls_ok = (krc == 0 && c4 == 0 && tj == 0 && tls_res == 0 &&
                  (uintptr_t)pthread_getspecific(g_key) == 0x1111 &&
                  errno == 11);
    printf("[musl-pthread-test] tls %s\n", tls_ok ? "ok" : "fail");

    printf("[musl-pthread-test] done\n");
    return 0;
}
