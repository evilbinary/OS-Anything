/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sched_sim.h"

static void usage(void) {
    printf("usage: sched [--workload NAME] [--seed N] [--json]\n");
    printf("workloads: two-tasks, bursty, mixed\n");
}

int main(int argc, char **argv) {
    const char *workload = "two-tasks";
    int seed = 1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) {
            workload = argv[++i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--json") == 0) {
            /* JSON is the default output. */
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage();
            return 2;
        }
    }

    oa_workload_t w;
    if (workload_build(workload, seed, &w) != 0) {
        printf("{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"%s\"}\n", workload);
        return 2;
    }

    oa_metrics_t m;
    int rc = sim_run(&w, &m);

    printf("{\"ok\":%s,\"workload\":\"%s\",\"seed\":%d,\"tasks\":%d,"
           "\"completed\":%d,\"makespan\":%d,\"throughput\":%.3f,"
           "\"avg_latency_ms\":%.3f,\"p99_latency_ms\":%.3f,"
           "\"max_wait_ms\":%.3f,\"max_wait_short_ms\":%.3f,\"fairness\":%.4f}\n",
           rc == 0 ? "true" : "false", workload, seed, w.n,
           m.completed, m.makespan, m.throughput,
           m.avg_latency, m.p99_latency, m.max_wait, m.max_wait_short, m.fairness);

    return rc == 0 ? 0 : 1;
}
