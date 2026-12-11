/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

/*
 * sched.c -- 这是你要改的文件。
 *
 * 当前实现：非抢占式 FIFO。
 *   谁先到，谁一直跑；跑完才换下一个。
 *
 * 它能让所有任务完成，但会让短任务被长任务堵住，
 * max_wait 和 p99 延迟会很难看。
 *
 * 你的目标：改 pick_next / on_tick，让 max_wait 降下来，
 * 同时别把 throughput 拖垮。
 */
#include "sched.h"

static oa_task_t *g_tasks;
static int g_n;

static int ready(int i, int now) {
    return g_tasks[i].arrival <= now && g_tasks[i].remaining > 0;
}

void sched_init(oa_task_t *tasks, int n) {
    g_tasks = tasks;
    g_n = n;
}

int sched_pick_next(int now, int current) {
    /* FIFO 不抢占：当前任务还能跑，就继续跑。 */
    if (current >= 0 && current < g_n && ready(current, now)) {
        return current;
    }

    int best = -1;
    for (int i = 0; i < g_n; i++) {
        if (!ready(i, now)) {
            continue;
        }
        if (best < 0 || g_tasks[i].arrival < g_tasks[best].arrival ||
            (g_tasks[i].arrival == g_tasks[best].arrival &&
             g_tasks[i].id < g_tasks[best].id)) {
            best = i;
        }
    }
    return best;
}

void sched_on_spawn(int now, int task_id) {
    (void)now;
    (void)task_id;
}

void sched_on_tick(int now, int task_id) {
    (void)now;
    (void)task_id;
}

void sched_on_exit(int now, int task_id) {
    (void)now;
    (void)task_id;
}
