/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_SCHED_H
#define OA_SCHED_H

typedef struct {
    int id;
    int arrival;
    int work;
    int remaining;
    int started;
    int first_run;
    int completion;
} __attribute__((aligned(8))) oa_task_t;

void sched_init(oa_task_t *tasks, int n);
int  sched_pick_next(int now, int current);
void sched_on_spawn(int now, int task_id);
void sched_on_tick(int now, int task_id);
void sched_on_exit(int now, int task_id);

/* 进程级调度策略：内核提供当前 CPU 可运行的 PID 列表，组件负责轮转。 */
void sched_reset_pid(void);
int sched_pick_pid(int cpu, const int *pids, int count);

#endif
