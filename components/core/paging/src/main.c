/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paging_sim.h"

static void usage(void) {
    printf("usage: paging [--workload NAME] [--seed N] [--json]\n");
    printf("workloads: sequential, hot-cold, random\n");
}

int main(int argc, char **argv) {
    const char *workload = "sequential";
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

    oa_paging_metrics_t m;
    if (paging_sim(workload, seed, &m) != 0) {
        printf("{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"%s\"}\n", workload);
        return 2;
    }

    printf("{\"ok\":true,\"workload\":\"%s\",\"seed\":%d,\"pages\":%d,\"frames\":%d,"
           "\"accesses\":%d,\"hits\":%d,\"faults\":%d,\"fault_rate\":%.4f}\n",
           workload, seed, m.pages, m.frames, m.accesses, m.hits, m.faults, m.fault_rate);
    return 0;
}
