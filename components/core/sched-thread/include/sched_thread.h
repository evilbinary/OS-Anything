/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Thread-level scheduling policy (sched-thread.v1).
 */

#ifndef OA_SCHED_THREAD_H
#define OA_SCHED_THREAD_H

#define OA_SCHED_THREAD_CPUS 8

void sched_thread_reset(void);
int sched_thread_pick(int cpu, int current, const int *tids, int count);

#endif
