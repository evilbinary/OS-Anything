/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "sched.h"

static oa_task_t *g_tasks;
static int g_n;
static int last_id;

static int ready(int i, int now) {
    return g_tasks[i].arrival <= now && g_tasks[i].remaining > 0;
}

void sched_init(oa_task_t *tasks, int n) {
    g_tasks = tasks;
    g_n = n;
    last_id = -1;
}

int sched_pick_next(int now, int current) {
    (void)current;
    for (int k = 1; k <= g_n; k++) {
        int i = (last_id + k) % g_n;
        if (ready(i, now)) {
            last_id = i;
            return i;
        }
    }
    return -1;
}

void sched_on_spawn(int now, int task_id) {
    (void)now;
    (void)task_id;
}

void sched_on_tick(int now, int task_id) {
    (void)now;
    (void)task_id;
}

void sched_on_exit(int now, int task_id) {
    (void)now;
    (void)task_id;
}
