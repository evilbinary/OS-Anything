/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_PAGING_SIM_H
#define OA_PAGING_SIM_H

typedef struct {
    int accesses;
    int hits;
    int faults;
    double fault_rate;
    int pages;
    int frames;
} oa_paging_metrics_t;

int paging_sim(const char *workload, int seed, oa_paging_metrics_t *out);

#endif
