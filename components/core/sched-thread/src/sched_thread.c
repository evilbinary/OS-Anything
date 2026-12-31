/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Per-CPU round-robin thread policy.  The kernel supplies the current CPU's
 * runnable TID list; this component only picks the next TID and never touches
 * thread state or execution contexts.
 */

#include "sched_thread.h"

static int g_cursor[OA_SCHED_THREAD_CPUS];

void sched_thread_reset(void) {
    for (int i = 0; i < OA_SCHED_THREAD_CPUS; i++) {
        g_cursor[i] = 0;
    }
}

int sched_thread_pick(int cpu, int current, const int *tids, int count) {
    if (cpu < 0 || cpu >= OA_SCHED_THREAD_CPUS || !tids || count <= 0) {
        return -1;
    }
    if (count == 1) {
        g_cursor[cpu] = tids[0];
        return tids[0];
    }
    int ref = current > 0 ? current : g_cursor[cpu];
    int best = -1;
    int best_delta = 0x7fffffff;
    for (int i = 0; i < count; i++) {
        int tid = tids[i];
        int delta = tid - ref;
        if (delta <= 0) {
            delta += 0x100000;
        }
        if (delta < best_delta) {
            best_delta = delta;
            best = tid;
        }
    }
    g_cursor[cpu] = best;
    return best;
}
