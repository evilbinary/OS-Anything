/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Process-level round-robin policy.  The kernel owns the ready list and
 * passes the PIDs that may run on the current CPU; this component only keeps
 * a per-CPU cursor so the policy is shared by every kernel.
 */

#include "sched.h"

#define OA_SCHED_MAX_CPUS 8

static int g_last_pid[OA_SCHED_MAX_CPUS];

void sched_reset_pid(void) {
    for (int cpu = 0; cpu < OA_SCHED_MAX_CPUS; cpu++) {
        g_last_pid[cpu] = -1;
    }
}

int sched_pick_pid(int cpu, const int *pids, int count) {
    if (cpu < 0 || cpu >= OA_SCHED_MAX_CPUS || !pids || count <= 0) {
        return -1;
    }
    int last = g_last_pid[cpu];
    int next = -1;
    int smallest = 0x7FFFFFFF;
    for (int i = 0; i < count; i++) {
        int pid = pids[i];
        if (pid <= 0) {
            continue;
        }
        if (pid < smallest) {
            smallest = pid;
        }
        if (pid > last && (next < 0 || pid < next)) {
            next = pid;
        }
    }
    if (next < 0) {
        next = smallest == 0x7FFFFFFF ? -1 : smallest;
    }
    g_last_pid[cpu] = next;
    return next;
}
