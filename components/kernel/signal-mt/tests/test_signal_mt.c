/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Host unit tests for signal-mt with thread.v1/PMM stubs.
 */

#include <stdio.h>
#include <string.h>

#include "signal_mt.h"
#include "thread.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define MOCK_PAGES 32
static unsigned char g_pages[MOCK_PAGES][4096] __attribute__((aligned(4096)));
static int g_page_next;

void *pmm_alloc(void) {
    if (g_page_next >= MOCK_PAGES) {
        return 0;
    }
    return g_pages[g_page_next++];
}

#define MAX_TIDS 8
static oa_tid_t g_current;
static int g_exists[MAX_TIDS];
static int g_tgid[MAX_TIDS];
static int g_state[MAX_TIDS];
static int g_wake_count;

oa_tid_t thread_current(void) {
    return g_current;
}

oa_tid_t thread_first(void) {
    for (int i = 1; i < MAX_TIDS; i++) {
        if (g_exists[i]) {
            return i;
        }
    }
    return 0;
}

oa_tid_t thread_next(oa_tid_t tid) {
    for (int i = tid + 1; i < MAX_TIDS; i++) {
        if (g_exists[i]) {
            return i;
        }
    }
    return 0;
}

int thread_info(oa_tid_t tid, oa_thread_info_t *info) {
    if (!info || tid <= 0 || tid >= MAX_TIDS || !g_exists[tid]) {
        return OA_THREAD_EINVAL;
    }
    memset(info, 0, sizeof(*info));
    info->tid = tid;
    info->tgid = g_tgid[tid];
    info->state = g_state[tid];
    return OA_THREAD_OK;
}

int thread_wake(oa_tid_t tid) {
    if (tid <= 0 || tid >= MAX_TIDS || !g_exists[tid]) {
        return OA_THREAD_EINVAL;
    }
    if (g_state[tid] == OA_THREAD_STATE_BLOCKED) {
        g_state[tid] = OA_THREAD_STATE_RUNNABLE;
        g_wake_count++;
    }
    return OA_THREAD_OK;
}

static void reset_state(void) {
    g_current = 0;
    g_wake_count = 0;
    g_page_next = 0;
    memset(g_exists, 0, sizeof(g_exists));
    memset(g_tgid, 0, sizeof(g_tgid));
    for (int i = 0; i < MAX_TIDS; i++) {
        g_state[i] = OA_THREAD_STATE_RUNNABLE;
    }
    g_exists[1] = 1;
    g_tgid[1] = 1;
    g_current = 1;
}

int main(void) {
    reset_state();
    CHECK(signal_mt_init() == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_create(1) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_send(1, 10, 7) == OA_SIGNAL_MT_OK);
    int sig = 0;
    int sender = 0;
    int code = 0;
    long long value = 0;
    CHECK(signal_mt_process_take_info(1, ~0UL, &sig, &sender, &code,
                                      &value) == OA_SIGNAL_MT_OK);
    CHECK(sig == 10 && sender == 7 && code == 0 && value == 0);
    sig = -1;
    CHECK(signal_mt_process_take_info(1, ~0UL, &sig, &sender, &code,
                                      &value) == OA_SIGNAL_MT_OK);
    CHECK(sig == 0);

    CHECK(signal_mt_process_send_sigqueue(1, 12, 9, 0x1234) ==
          OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_take_info(1, ~0UL, &sig, &sender, &code,
                                      &value) == OA_SIGNAL_MT_OK);
    CHECK(sig == 12 && sender == 9 && code == -1 && value == 0x1234);

    /* Blocked mask is inherited by fork children, pending is not. */
    CHECK(signal_mt_process_set_blocked(1, 1UL << 9) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_is_blocked(1, 10) == 1);
    CHECK(signal_mt_process_send(1, 10, 3) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_deliverable(1, 10) == 0);
    CHECK(signal_mt_process_fork(1, 2) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_is_blocked(2, 10) == 1);
    CHECK(signal_mt_process_deliverable(2, 10) == 0);
    CHECK(signal_mt_process_remove(1) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_send(1, 10, 3) == OA_SIGNAL_MT_ESRCH);

    /* Unblocked blocked thread gets woken when a signal arrives. */
    g_exists[2] = 1;
    g_tgid[2] = 2;
    g_state[2] = OA_THREAD_STATE_BLOCKED;
    CHECK(signal_mt_thread_set_blocked(2, 0) == OA_SIGNAL_MT_OK);
    g_wake_count = 0;
    CHECK(signal_mt_process_send_info(2, 14, 4, 5, 77) ==
          OA_SIGNAL_MT_OK);
    CHECK(g_wake_count == 1);
    CHECK(g_state[2] == OA_THREAD_STATE_RUNNABLE);
    CHECK(signal_mt_process_take_info(2, ~0UL, &sig, &sender, &code,
                                      &value) == OA_SIGNAL_MT_OK);
    CHECK(sig == 14 && sender == 4 && code == 5 && value == 77);

    /* Thread-directed signal metadata and clone copy. */
    CHECK(signal_mt_thread_set_blocked(2, 1UL << 13) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_send_info(2, 15, 11, 6, 88) ==
          OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_deliverable(2) == 1);
    CHECK(signal_mt_thread_take_info(2, &sig, &sender, &code, &value) ==
          OA_SIGNAL_MT_OK);
    CHECK(sig == 15 && sender == 11 && code == 6 && value == 88);

    g_exists[3] = 1;
    g_tgid[3] = 2;
    CHECK(signal_mt_thread_copy(2, 3) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_is_blocked(3, 14) == 1);
    CHECK(signal_mt_thread_is_blocked(3, 15) == 0);
    CHECK(signal_mt_thread_send(3, 16, 2) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_take(3, &sig, &sender) == OA_SIGNAL_MT_OK);
    CHECK(sig == 16 && sender == 2);
    CHECK(signal_mt_thread_clear(3) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_thread_is_blocked(3, 14) == 0);

    /* process clear keeps mask, process remove drops child threads too. */
    CHECK(signal_mt_process_set_blocked(2, 1UL << 9) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_send(2, 10, 1) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_clear(2) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_take(2, ~0UL, &sig, &sender) ==
          OA_SIGNAL_MT_OK);
    CHECK(sig == 0);
    g_state[2] = OA_THREAD_STATE_EXITED;
    g_state[3] = OA_THREAD_STATE_EXITED;
    CHECK(signal_mt_process_is_blocked(2, 10) == 1);
    CHECK(signal_mt_process_remove(2) == OA_SIGNAL_MT_OK);
    CHECK(signal_mt_process_send(2, 10, 1) == OA_SIGNAL_MT_ESRCH);

    if (failures) {
        printf("signal-mt: %d test(s) failed\n", failures);
        return 1;
    }
    printf("signal-mt: all tests passed\n");
    return 0;
}
