/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for futex wait queues.
 */

#include <stdio.h>

#include "futex.h"
#include "thread.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* ---- thread.v1 stubs ---------------------------------------------------- */
#define MAX_TIDS 8
static oa_tid_t g_current;
static int g_state[MAX_TIDS];
static int g_tgid[MAX_TIDS];

oa_tid_t thread_current(void) {
    return g_current;
}

int thread_info(oa_tid_t tid, oa_thread_info_t *info) {
    if (!info || tid <= 0 || tid > MAX_TIDS) {
        return OA_THREAD_EINVAL;
    }
    info->tid = tid;
    info->tgid = g_tgid[tid];
    info->state = g_state[tid];
    return OA_THREAD_OK;
}

int thread_block(oa_tid_t tid) {
    if (tid <= 0 || tid > MAX_TIDS || g_state[tid] != 1) {
        return OA_THREAD_EINVAL;
    }
    g_state[tid] = 2;
    return OA_THREAD_OK;
}

int thread_wake(oa_tid_t tid) {
    if (tid <= 0 || tid > MAX_TIDS || g_state[tid] != 2) {
        return OA_THREAD_EINVAL;
    }
    g_state[tid] = 1;
    return OA_THREAD_OK;
}

int thread_priority(oa_tid_t tid) {
    (void)tid;
    return 0;
}

int thread_set_result(oa_tid_t tid, unsigned long value) {
    (void)tid;
    (void)value;
    return OA_THREAD_OK;
}

void *aspace_current(void) {
    return 0;
}

unsigned long aspace_translate(void *space, unsigned long va) {
    (void)space;
    (void)va;
    return 0;
}

static int g_irq_disabled;
static int g_irq_save_count;

unsigned long cpu_flags_save(void) {
    return 0;
}

void cpu_flags_restore(unsigned long flags) {
    (void)flags;
    g_irq_disabled = 0;
}

void cpu_irq_disable(void) {
    g_irq_disabled = 1;
    g_irq_save_count++;
}

void cpu_irq_enable(void) {
    g_irq_disabled = 0;
}

static void reset_state(void) {
    g_current = 0;
    for (int i = 0; i < MAX_TIDS; i++) {
        g_state[i] = 1;
        g_tgid[i] = 1;
    }
    for (int i = 3; i < MAX_TIDS; i++) {
        g_tgid[i] = 2;
    }
}

int main(void) {
    static unsigned int word = 0;
    static unsigned int other_word = 0;
    static unsigned char unaligned[8];

    reset_state();
    CHECK(futex_init() == 0);
    CHECK(futex_wake(&word, 1) == 0);
    CHECK(futex_wait(0, 0) == OA_FUTEX_EINVAL);
    CHECK(futex_wait((void *)(unaligned + 1), 0) == OA_FUTEX_EINVAL);
    CHECK(futex_wait(&word, 1) == OA_FUTEX_EAGAIN);

    /* Basic wait/wake. */
    g_current = 1;
    word = 0;
    CHECK(futex_wait(&word, 0) == OA_FUTEX_OK);
    CHECK(g_state[1] == 2);
    CHECK(futex_wake(&other_word, 1) == 0);
    CHECK(g_state[1] == 2);
    CHECK(futex_wake(&word, 1) == 1);
    CHECK(g_state[1] == 1);
    CHECK(futex_wake(&word, 1) == 0);

    /* Multiple waiters, count-limited wake in FIFO order. */
    g_current = 2;
    word = 5;
    CHECK(futex_wait(&word, 5) == OA_FUTEX_OK);
    g_current = 3;
    CHECK(futex_wait(&word, 5) == OA_FUTEX_OK);
    CHECK(g_state[2] == 2 && g_state[3] == 2);
    CHECK(futex_wake(&word, 1) == 1);
    CHECK(g_state[2] == 1 && g_state[3] == 2);
    CHECK(futex_wake(&word, 0) == 0);
    CHECK(futex_wake(&word, 10) == 1);
    CHECK(g_state[3] == 1);

    /* remove_tid / remove_pid cleanup. */
    g_current = 4;
    CHECK(futex_wait(&word, 5) == OA_FUTEX_OK);
    g_current = 5;
    CHECK(futex_wait(&word, 5) == OA_FUTEX_OK);
    CHECK(futex_remove_tid(4) == 1);
    CHECK(futex_remove_tid(4) == 0);
    CHECK(futex_remove_pid(1) == 0);
    CHECK(futex_remove_pid(2) == 1);
    CHECK(futex_wake(&word, 10) == 0);

    /* Queue capacity. */
    futex_init();
    for (int i = 0; i < 512; i++) {
        g_current = 1;
        g_state[1] = 1;
        CHECK(futex_wait(&word, 5) == OA_FUTEX_OK);
    }
    g_current = 1;
    CHECK(futex_wait(&word, 5) == OA_FUTEX_ENOMEM);
    CHECK(futex_wake(&word, 100) == 1);
    CHECK(futex_wake(&word, 100) == 0);

    /* Timed wait: only wake once deadline ticks are reached. */
    futex_init();
    g_current = 2;
    g_state[2] = 1;
    word = 0;
    CHECK(futex_wait_until(&word, 0, 10) == OA_FUTEX_OK);
    CHECK(g_state[2] == 2);
    CHECK(futex_wake_expired(9) == 0);
    CHECK(g_state[2] == 2);
    CHECK(futex_wake_expired(10) == 1);
    CHECK(g_state[2] == 1);
    CHECK(futex_wake_expired(10) == 0);
    CHECK(futex_wait_until(&word, 1, 10) == OA_FUTEX_EAGAIN);
    CHECK(futex_wait_until((void *)(unaligned + 1), 0, 10) ==
          OA_FUTEX_EINVAL);

    if (failures) {
        printf("futex: %d test(s) failed\n", failures);
        return 1;
    }
    printf("futex: all tests passed\n");
    return 0;
}
