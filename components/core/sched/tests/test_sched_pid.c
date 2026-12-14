/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Host test for the per-CPU PID round-robin policy used by kernel-posix and
 * the microkernel.
 */

#include <stdio.h>

#include "sched.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    int pids[] = {3, 5, 7};

    sched_reset_pid();
    CHECK(sched_pick_pid(0, pids, 3) == 3);
    CHECK(sched_pick_pid(0, pids, 3) == 5);
    CHECK(sched_pick_pid(0, pids, 3) == 7);
    CHECK(sched_pick_pid(0, pids, 3) == 3);

    CHECK(sched_pick_pid(1, pids, 3) == 3);
    CHECK(sched_pick_pid(1, pids, 3) == 5);

    int sparse[] = {9, 2};
    sched_reset_pid();
    CHECK(sched_pick_pid(0, sparse, 2) == 2);
    CHECK(sched_pick_pid(0, sparse, 2) == 9);

    CHECK(sched_pick_pid(0, 0, 0) == -1);
    CHECK(sched_pick_pid(-1, pids, 3) == -1);
    CHECK(sched_pick_pid(8, pids, 3) == -1);

    if (failures) {
        printf("sched-pid tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("sched-pid tests: ok\n");
    return 0;
}
