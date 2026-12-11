/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "paging_sim.h"
#include "vm.h"

#define OA_MAX_ACCESSES 512

typedef struct {
    int accesses;
    int pages;
    int frames;
    int refs[OA_MAX_ACCESSES];
} oa_workload_t;

static unsigned rng_state;

static unsigned rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

int strcmp(const char *a, const char *b);

static int workload_build(const char *name, int seed, oa_workload_t *w) {
    *w = (oa_workload_t){0};
    w->pages = 8;
    w->frames = 8;
    rng_state = (unsigned)seed;

    if (strcmp(name, "sequential") == 0) {
        for (int pass = 0; pass < 3; pass++) {
            for (int p = 0; p < w->pages; p++) {
                w->refs[w->accesses++] = p;
            }
        }
        return 0;
    }

    if (strcmp(name, "hot-cold") == 0) {
        w->pages = 32;
        for (int round = 0; round < 10; round++) {
            for (int p = 0; p < 6; p++) {
                w->refs[w->accesses++] = p;
            }
            w->refs[w->accesses++] = 6 + round;
        }
        return 0;
    }

    if (strcmp(name, "random") == 0) {
        w->pages = 6;
        for (int i = 0; i < 120; i++) {
            w->refs[w->accesses++] = (int)(rng_next() % (unsigned)w->pages);
        }
        return 0;
    }

    return -1;
}

int paging_sim(const char *workload, int seed, oa_paging_metrics_t *m) {
    oa_workload_t w;
    if (workload_build(workload, seed, &w) != 0) {
        return -1;
    }

    oa_vm_t vm;
    *m = (oa_paging_metrics_t){0};
    m->accesses = w.accesses;
    m->pages = w.pages;
    m->frames = w.frames;

    vm_init(&vm, w.pages, w.frames);
    for (int i = 0; i < w.accesses; i++) {
        if (vm_access(&vm, w.refs[i], i)) {
            m->hits++;
        } else {
            m->faults++;
        }
    }
    m->fault_rate = m->accesses > 0 ? (double)m->faults / (double)m->accesses : 0.0;
    return 0;
}
