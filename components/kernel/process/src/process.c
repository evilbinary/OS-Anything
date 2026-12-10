/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "process.h"
#include "exception.h"

#define OA_PROCESS_MAX 8

typedef struct {
    int used;
    void *frame;
    void *aspace;
} oa_process_t;

static oa_process_t g_processes[OA_PROCESS_MAX];
static oa_pid_t g_current;

int process_init(void) {
    for (int i = 0; i < OA_PROCESS_MAX; i++) {
        g_processes[i].used = 0;
        g_processes[i].frame = 0;
        g_processes[i].aspace = 0;
    }
    g_current = 0;
    return 0;
}

oa_pid_t process_create(void (*entry)(void *),
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size) {
    if (!entry || !user_stack_top || !kernel_stack || kernel_stack_size < 4096) {
        return -22;
    }
    for (int pid = 1; pid < OA_PROCESS_MAX; pid++) {
        if (!g_processes[pid].used) {
            void *frame = exception_frame_create_user(entry,
                                                      arg,
                                                      kernel_stack,
                                                      kernel_stack_size,
                                                      user_stack_top,
                                                      0);
            g_processes[pid].used = 1;
            g_processes[pid].frame = frame;
            g_processes[pid].aspace = 0;
            return pid;
        }
    }
    return -28;
}

void *process_frame(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return 0;
    }
    return g_processes[pid].frame;
}

int process_set_frame(oa_pid_t pid, void *frame) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used || !frame) {
        return -22;
    }
    g_processes[pid].frame = frame;
    return 0;
}

int process_set_aspace(oa_pid_t pid, void *space) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used || !space) {
        return -22;
    }
    g_processes[pid].aspace = space;
    return 0;
}

void *process_aspace(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return 0;
    }
    return g_processes[pid].aspace;
}

oa_pid_t process_current(void) {
    return g_current;
}

int process_set_current(oa_pid_t pid) {
    if (pid < 0 || pid >= OA_PROCESS_MAX || (pid > 0 && !g_processes[pid].used)) {
        return -22;
    }
    g_current = pid;
    return 0;
}

int process_count(void) {
    int count = 0;
    for (int i = 1; i < OA_PROCESS_MAX; i++) {
        if (g_processes[i].used) {
            count++;
        }
    }
    return count;
}
