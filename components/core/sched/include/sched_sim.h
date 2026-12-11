/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_SIM_H
#define OA_SIM_H

#include "sched.h"

#define OA_MAX_TASKS 64

typedef struct {
    const char *name;
    int n;
    oa_task_t tasks[OA_MAX_TASKS];
} oa_workload_t;

typedef struct {
    int n;
    int completed;
    int makespan;
    double throughput;
    double avg_latency;
    double p99_latency;
    double max_wait;
    double max_wait_short;
    double fairness;
} oa_metrics_t;

int workload_build(const char *name, int seed, oa_workload_t *out);
int sim_run(oa_workload_t *w, oa_metrics_t *m);
int sched_sim(const char *workload, int seed, oa_metrics_t *out);

#endif
