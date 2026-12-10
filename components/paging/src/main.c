#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vm.h"

#define OA_MAX_ACCESSES 512

typedef struct {
    int accesses;
    int pages;
    int frames;
    int refs[OA_MAX_ACCESSES];
} oa_workload_t;

typedef struct {
    int accesses;
    int hits;
    int faults;
    double fault_rate;
    int pages;
    int frames;
} oa_metrics_t;

static unsigned rng_state;

static unsigned rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static int workload_build(const char *name, int seed, oa_workload_t *w) {
    memset(w, 0, sizeof(*w));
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
        /* 6 个热页 + 每轮一个冷页；热页应该留在内存里。 */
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

static void sim_run(oa_workload_t *w, oa_metrics_t *m) {
    oa_vm_t vm;
    memset(m, 0, sizeof(*m));
    m->accesses = w->accesses;
    m->pages = w->pages;
    m->frames = w->frames;

    vm_init(&vm, w->pages, w->frames);
    for (int i = 0; i < w->accesses; i++) {
        if (vm_access(&vm, w->refs[i], i)) {
            m->hits++;
        } else {
            m->faults++;
        }
    }
    m->fault_rate = m->accesses > 0 ? (double)m->faults / (double)m->accesses : 0.0;
}

static void usage(void) {
    printf("usage: paging [--workload NAME] [--seed N] [--json]\n");
    printf("workloads: sequential, hot-cold, random\n");}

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

    oa_workload_t w;
    if (workload_build(workload, seed, &w) != 0) {
        printf("{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"%s\"}\n", workload);
        return 2;
    }

    oa_metrics_t m;
    sim_run(&w, &m);

    printf("{\"ok\":true,\"workload\":\"%s\",\"seed\":%d,\"pages\":%d,\"frames\":%d,"
           "\"accesses\":%d,\"hits\":%d,\"faults\":%d,\"fault_rate\":%.4f}\n",
           workload, seed, m.pages, m.frames, m.accesses, m.hits, m.faults, m.fault_rate);
    return 0;
}
