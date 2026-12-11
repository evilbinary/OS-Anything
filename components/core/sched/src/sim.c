/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "sched_sim.h"

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static void sort_doubles(double *a, int n) {
    for (int i = 1; i < n; i++) {
        double key = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > key) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = key;
    }
}

int sim_run(oa_workload_t *w, oa_metrics_t *m) {
    *m = (oa_metrics_t){0};
    m->n = w->n;

    sched_init(w->tasks, w->n);

    int current = -1;
    int completed = 0;
    int t = 0;
    const int max_ticks = 1000000;

    for (; t < max_ticks; t++) {
        for (int i = 0; i < w->n; i++) {
            if (w->tasks[i].arrival == t) {
                sched_on_spawn(t, i);
            }
        }

        int next = sched_pick_next(t, current);
        if (next < 0 || next >= w->n) {
            next = -1;
        } else if (w->tasks[next].remaining <= 0 || w->tasks[next].arrival > t) {
            next = -1;
        }

        if (next >= 0) {
            if (!w->tasks[next].started) {
                w->tasks[next].started = 1;
                w->tasks[next].first_run = t;
            }

            w->tasks[next].remaining--;
            sched_on_tick(t, next);

            if (w->tasks[next].remaining == 0) {
                w->tasks[next].completion = t + 1;
                completed++;
                sched_on_exit(t + 1, next);
                if (next == current) {
                    current = -1;
                }
            } else {
                current = next;
            }
        }

        if (completed == w->n) {
            t++;
            break;
        }
    }

    m->completed = completed;
    m->makespan = t;
    m->throughput = (double)completed * 1000.0 / (double)(t > 0 ? t : 1);

    double latencies[OA_MAX_TASKS];
    double waits[OA_MAX_TASKS];
    double sum_wait = 0.0;

    for (int i = 0; i < w->n; i++) {
        if (w->tasks[i].completion < 0) {
            latencies[i] = 1e9;
            waits[i] = 1e9;
        } else {
            latencies[i] = (double)(w->tasks[i].completion - w->tasks[i].arrival);
            waits[i] = latencies[i] - (double)w->tasks[i].work;
            if (waits[i] < 0.0) {
                waits[i] = 0.0;
            }
        }
        sum_wait += waits[i];
    }

    double max_wait = 0.0;
    double max_wait_short = 0.0;
    double sum_latency = 0.0;
    for (int i = 0; i < w->n; i++) {
        if (waits[i] > max_wait) {
            max_wait = waits[i];
        }
        if (w->tasks[i].work <= 8 && waits[i] > max_wait_short) {
            max_wait_short = waits[i];
        }
        sum_latency += latencies[i];
    }

    sort_doubles(latencies, w->n);
    int p99_index = (int)(0.99 * (double)w->n);    if (p99_index >= w->n) {
        p99_index = w->n - 1;
    }

    double jain_sum = 0.0;
    double jain_sq = 0.0;
    for (int i = 0; i < w->n; i++) {
        double x = waits[i] + 1.0;
        jain_sum += x;
        jain_sq += x * x;
    }

    m->avg_latency = w->n > 0 ? sum_latency / (double)w->n : 0.0;
    m->p99_latency = w->n > 0 ? latencies[p99_index] : 0.0;
    m->max_wait = max_wait;
    m->max_wait_short = max_wait_short;
    m->fairness = (jain_sq > 0.0) ? (jain_sum * jain_sum) / ((double)w->n * jain_sq) : 0.0;

    (void)sum_wait;

    return completed == w->n ? 0 : -1;
}

int sched_sim(const char *workload, int seed, oa_metrics_t *out) {
    oa_workload_t w;
    if (workload_build(workload, seed, &w) != 0) {
        return -1;
    }
    return sim_run(&w, out);
}
