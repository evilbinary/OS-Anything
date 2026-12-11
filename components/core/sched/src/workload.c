/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "sched_sim.h"

int strcmp(const char *a, const char *b);

static unsigned rng_state;

static unsigned rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static void add(oa_workload_t *w, int arrival, int work) {
    if (w->n >= OA_MAX_TASKS) {
        return;
    }
    int i = w->n++;
    w->tasks[i].id = i;
    w->tasks[i].arrival = arrival;
    w->tasks[i].work = work;
    w->tasks[i].remaining = work;
    w->tasks[i].started = 0;
    w->tasks[i].first_run = -1;
    w->tasks[i].completion = -1;
}

int workload_build(const char *name, int seed, oa_workload_t *w) {
    *w = (oa_workload_t){0};
    w->name = name;
    rng_state = (unsigned)seed;

    if (strcmp(name, "two-tasks") == 0) {
        add(w, 0, 20);
        add(w, 1, 5);
        return 0;
    }

    if (strcmp(name, "bursty") == 0) {
        add(w, 0, 30);
        add(w, 0, 1);
        add(w, 0, 1);
        add(w, 0, 1);
        add(w, 5, 1);
        add(w, 5, 1);
        add(w, 5, 1);
        add(w, 5, 1);
        return 0;
    }

    if (strcmp(name, "mixed") == 0) {
        /* 一个长批处理任务 + 七个短交互任务。短任务不该被长任务堵住。 */
        add(w, 0, 20);
        for (int i = 0; i < 7; i++) {
            add(w, i, 1);
        }
        return 0;
    }

    return -1;
}
