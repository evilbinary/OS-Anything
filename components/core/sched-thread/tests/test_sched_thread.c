/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for the per-CPU thread round-robin policy
 * (sched-thread.v1).
 */

#include <stdio.h>

#include "sched_thread.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    const int tids[] = {3, 5, 7};

    sched_thread_reset();
    CHECK(sched_thread_pick(0, 0, tids, 3) == 3);
    CHECK(sched_thread_pick(0, 3, tids, 3) == 5);
    CHECK(sched_thread_pick(0, 5, tids, 3) == 7);
    CHECK(sched_thread_pick(0, 7, tids, 3) == 3);
    CHECK(sched_thread_pick(0, 3, tids, 3) == 5);

    /* Each CPU keeps an independent cursor. */
    sched_thread_reset();
    CHECK(sched_thread_pick(0, 0, tids, 3) == 3);
    CHECK(sched_thread_pick(1, 0, tids, 3) == 3);
    CHECK(sched_thread_pick(0, 3, tids, 3) == 5);
    CHECK(sched_thread_pick(1, 3, tids, 3) == 5);
    CHECK(sched_thread_pick(0, 5, tids, 3) == 7);
    CHECK(sched_thread_pick(1, 5, tids, 3) == 7);

    /* Current missing from candidates resumes after the last picked TID. */
    sched_thread_reset();
    CHECK(sched_thread_pick(0, 0, tids, 3) == 3);
    CHECK(sched_thread_pick(0, 9, tids, 3) == 5);
    CHECK(sched_thread_pick(0, 0, tids, 3) == 7);

    /* Unknown current and unknown cursor fall back to the first candidate. */
    sched_thread_reset();
    CHECK(sched_thread_pick(2, 0, tids, 3) == 3);
    const int other[] = {11, 13};
    CHECK(sched_thread_pick(2, 0, other, 2) == 11);
    CHECK(sched_thread_pick(2, 0, other, 2) == 13);

    /* Single candidate and list shrinks. */
    const int one[] = {42};
    sched_thread_reset();
    CHECK(sched_thread_pick(0, 0, one, 1) == 42);
    CHECK(sched_thread_pick(0, 42, one, 1) == 42);

    /* Invalid inputs. */
    CHECK(sched_thread_pick(-1, 0, tids, 3) == -1);
    CHECK(sched_thread_pick(OA_SCHED_THREAD_CPUS, 0, tids, 3) == -1);
    CHECK(sched_thread_pick(0, 0, 0, 0) == -1);
    CHECK(sched_thread_pick(0, 0, tids, -1) == -1);
    CHECK(sched_thread_pick(0, 0, 0, 1) == -1);

    if (failures) {
        printf("sched-thread tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("sched-thread tests: ok\n");
    return 0;
}
