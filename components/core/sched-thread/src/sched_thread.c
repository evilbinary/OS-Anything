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

static int find_index(const int *tids, int count, int tid) {
    for (int i = 0; i < count; i++) {
        if (tids[i] == tid) {
            return i;
        }
    }
    return -1;
}

int sched_thread_pick(int cpu, int current, const int *tids, int count) {
    if (cpu < 0 || cpu >= OA_SCHED_THREAD_CPUS || !tids || count <= 0) {
        return -1;
    }
    int start = 0;
    int index = current > 0 ? find_index(tids, count, current) : -1;
    if (index >= 0) {
        start = (index + 1) % count;
    } else {
        int last_index = find_index(tids, count, g_cursor[cpu]);
        if (last_index >= 0) {
            start = (last_index + 1) % count;
        }
    }
    int next = tids[start];
    g_cursor[cpu] = next;
    return next;
}
