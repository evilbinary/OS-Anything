/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "process.h"
#include "exception.h"
#include "cpu.h"

#define OA_PROCESS_MAX 8
#define OA_KERNEL_STACK_SIZE 8192
#define OA_PROCESS_CPUS 4

typedef struct {
    int used;
    int state; /* 1 runnable, 2 blocked, 3 dead */
    int exit_code;
    int parent;
    int waiting_for;
    int affinity; /* -1 default CPU0, >=0 pinned CPU */
    int cpu;      /* CPU currently running this PID, -1 if none */
    void *frame;
    void *aspace;
    char name[OA_PROCESS_NAME_MAX];
} oa_process_t;

static oa_process_t g_processes[OA_PROCESS_MAX];
static unsigned char g_kernel_stacks[OA_PROCESS_MAX][OA_KERNEL_STACK_SIZE]
    __attribute__((aligned(16)));
static oa_pid_t g_current[OA_PROCESS_CPUS];

void *memcpy(void *dst, const void *src, unsigned long n);

static void reap(oa_pid_t pid);
int process_is_available(oa_pid_t pid);

int process_init(void) {
    for (int i = 0; i < OA_PROCESS_MAX; i++) {
        g_processes[i].used = 0;
        g_processes[i].state = 0;
        g_processes[i].exit_code = 0;
        g_processes[i].parent = 0;
        g_processes[i].waiting_for = 0;
        g_processes[i].affinity = -1;
        g_processes[i].cpu = -1;
        g_processes[i].frame = 0;
        g_processes[i].aspace = 0;
        g_processes[i].name[0] = 0;
    }
    for (unsigned int i = 0; i < OA_PROCESS_CPUS; i++) {
        g_current[i] = 0;
    }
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
            g_processes[pid].state = 1;
            g_processes[pid].exit_code = 0;
            g_processes[pid].parent = process_current();
            g_processes[pid].waiting_for = 0;
            g_processes[pid].affinity = -1;
            g_processes[pid].cpu = -1;
            g_processes[pid].frame = frame;
            g_processes[pid].aspace = 0;
            g_processes[pid].name[0] = 0;
            return pid;
        }
    }
    return -28;
}

oa_pid_t process_create_user(void (*entry)(void *),
                             void *arg,
                             void *user_stack_top,
                             void *aspace) {
    if (!entry || !user_stack_top || !aspace) {
        return -22;
    }
    for (int pid = 1; pid < OA_PROCESS_MAX; pid++) {
        if (!g_processes[pid].used) {
            void *frame = exception_frame_create_user(
                entry,
                arg,
                g_kernel_stacks[pid],
                OA_KERNEL_STACK_SIZE,
                user_stack_top,
                0);
            g_processes[pid].used = 1;
            g_processes[pid].state = 1;
            g_processes[pid].exit_code = 0;
            g_processes[pid].parent = process_current();
            g_processes[pid].waiting_for = 0;
            g_processes[pid].affinity = -1;
            g_processes[pid].cpu = -1;
            g_processes[pid].frame = frame;
            g_processes[pid].aspace = aspace;
            g_processes[pid].name[0] = 0;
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

int process_set_user_args(oa_pid_t pid,
                          unsigned long argc,
                          unsigned long argv,
                          unsigned long envp) {
    void *frame = process_frame(pid);
    if (!frame) {
        return -22;
    }
    unsigned long *f = (unsigned long *)frame;
    f[0] = argc;
    f[1] = argv;
    f[2] = envp;
    return 0;
}

oa_pid_t process_fork(oa_pid_t parent, void *aspace) {
    if (parent <= 0 || parent >= OA_PROCESS_MAX || !g_processes[parent].used ||
        !g_processes[parent].frame || !aspace) {
        return -22;
    }
    for (int pid = 1; pid < OA_PROCESS_MAX; pid++) {
        if (!g_processes[pid].used) {
            unsigned long top =
                (unsigned long)(g_kernel_stacks[pid] + OA_KERNEL_STACK_SIZE) & ~15UL;
            unsigned long *frame =
                (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);
            memcpy(frame, g_processes[parent].frame, OA_EXCEPTION_FRAME_SIZE);
            frame[0] = 0;
            g_processes[pid].used = 1;
            g_processes[pid].state = 1;
            g_processes[pid].exit_code = 0;
            g_processes[pid].parent = parent;
            g_processes[pid].waiting_for = 0;
            g_processes[pid].affinity = g_processes[parent].affinity;
            g_processes[pid].cpu = -1;
            g_processes[pid].frame = frame;
            g_processes[pid].aspace = aspace;
            memcpy(g_processes[pid].name, g_processes[parent].name,
                   sizeof(g_processes[pid].name));
            return pid;
        }
    }
    return -28;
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

static unsigned int current_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_PROCESS_CPUS ? id : 0;
}

oa_pid_t process_current(void) {
    return g_current[current_slot()];
}

int process_set_current(oa_pid_t pid) {
    if (pid < 0 || pid >= OA_PROCESS_MAX || (pid > 0 && !g_processes[pid].used)) {
        return -22;
    }
    unsigned int slot = current_slot();
    oa_pid_t old = g_current[slot];
    if (old > 0 && old < OA_PROCESS_MAX && g_processes[old].cpu == (int)slot) {
        g_processes[old].cpu = -1;
    }
    g_current[slot] = pid;
    if (pid > 0) {
        g_processes[pid].cpu = (int)slot;
    }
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

int process_info(oa_pid_t pid, oa_process_info_t *info) {
    if (!info || pid <= 0 || pid >= OA_PROCESS_MAX ||
        !g_processes[pid].used) {
        return -22;
    }
    info->pid = pid;
    info->parent = g_processes[pid].parent;
    info->state = g_processes[pid].state;
    info->exit_code = g_processes[pid].exit_code;
    int i = 0;
    while (i < OA_PROCESS_NAME_MAX - 1 && g_processes[pid].name[i]) {
        info->name[i] = g_processes[pid].name[i];
        i++;
    }
    info->name[i] = 0;
    return 0;
}

int process_set_name(oa_pid_t pid, const char *name) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return -22;
    }
    int i = 0;
    if (name) {
        while (i < OA_PROCESS_NAME_MAX - 1 && name[i]) {
            g_processes[pid].name[i] = name[i];
            i++;
        }
    }
    g_processes[pid].name[i] = 0;
    return 0;
}

const char *process_name(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return "";
    }
    return g_processes[pid].name;
}

static int wake_parent(oa_pid_t child, int code) {
    int parent = g_processes[child].parent;
    if (parent <= 0 || parent >= OA_PROCESS_MAX || !g_processes[parent].used) {
        return 0;
    }
    if (g_processes[parent].state != 2) {
        return 0;
    }
    if (g_processes[parent].waiting_for != 0 &&
        g_processes[parent].waiting_for != child) {
        return 0;
    }
    g_processes[parent].state = 1;
    g_processes[parent].waiting_for = 0;
    if (g_processes[parent].frame) {
        ((unsigned long *)g_processes[parent].frame)[0] = (unsigned long)code;
    }
    return 1;
}

int process_exit(oa_pid_t pid, int code) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return -22;
    }
    for (int i = 1; i < OA_PROCESS_MAX; i++) {
        if (i != pid && g_processes[i].used && g_processes[i].parent == pid) {
            g_processes[i].parent = 0;
        }
    }
    g_processes[pid].state = 3;
    g_processes[pid].exit_code = code;
    if (wake_parent(pid, code)) {
        reap(pid);
    }
    return 0;
}

oa_pid_t process_next_runnable(oa_pid_t current) {
    unsigned int cpu = cpu_id();
    for (int step = 1; step < OA_PROCESS_MAX; step++) {
        int pid = current + step;
        while (pid >= OA_PROCESS_MAX) {
            pid -= (OA_PROCESS_MAX - 1);
        }
        if (pid == current) {
            continue;
        }
        if (process_is_available(pid) && g_processes[pid].cpu != (int)cpu) {
            return pid;
        }
    }
    return 0;
}

int process_exit_code(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        g_processes[pid].state != 3) {
        return -22;
    }
    return g_processes[pid].exit_code;
}

int process_is_runnable(oa_pid_t pid) {
    return pid > 0 && pid < OA_PROCESS_MAX && g_processes[pid].used &&
           g_processes[pid].state == 1;
}

int process_is_available(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        g_processes[pid].state != 1) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    int owner = g_processes[pid].cpu;
    if (owner >= 0 && owner != (int)cpu) {
        return 0;
    }
    int affinity = g_processes[pid].affinity;
    if (affinity < 0) {
        return cpu == 0;
    }
    return (unsigned int)affinity == cpu;
}

int process_affinity(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return -22;
    }
    return g_processes[pid].affinity;
}

int process_set_affinity(oa_pid_t pid, int cpu) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        cpu < -1 || cpu >= OA_PROCESS_CPUS) {
        return -22;
    }
    g_processes[pid].affinity = cpu;
    return 0;
}

int process_is_blocked(oa_pid_t pid) {
    return pid > 0 && pid < OA_PROCESS_MAX && g_processes[pid].used &&
           g_processes[pid].state == 2;
}

int process_is_stopped(oa_pid_t pid) {
    return pid > 0 && pid < OA_PROCESS_MAX && g_processes[pid].used &&
           g_processes[pid].state == 4;
}

int process_stop(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        g_processes[pid].state != 1) {
        return -22;
    }
    g_processes[pid].state = 4;
    g_processes[pid].waiting_for = 0;
    return 0;
}

int process_continue(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used) {
        return -22;
    }
    if (g_processes[pid].state == 4) {
        g_processes[pid].state = 1;
    }
    return 0;
}

static void reap(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX) {
        return;
    }
    g_processes[pid].used = 0;
    g_processes[pid].state = 0;
    g_processes[pid].exit_code = 0;
    g_processes[pid].parent = 0;
    g_processes[pid].waiting_for = 0;
    g_processes[pid].affinity = -1;
    g_processes[pid].cpu = -1;
    g_processes[pid].frame = 0;
    g_processes[pid].aspace = 0;
    g_processes[pid].name[0] = 0;
}

oa_pid_t process_wait(oa_pid_t pid, int *code) {
    if (pid > 0) {
        if (pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
            g_processes[pid].state != 3) {
            return 0;
        }
        if (code) {
            *code = g_processes[pid].exit_code;
        }
        reap(pid);
        return pid;
    }
    for (int i = 1; i < OA_PROCESS_MAX; i++) {
        if (g_processes[i].used && g_processes[i].state == 3) {
            if (code) {
                *code = g_processes[i].exit_code;
            }
            reap(i);
            return i;
        }
    }
    return 0;
}

int process_set_parent(oa_pid_t pid, oa_pid_t parent) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        parent < 0 || parent >= OA_PROCESS_MAX) {
        return -22;
    }
    g_processes[pid].parent = parent;
    return 0;
}

int process_try_wait(oa_pid_t pid, int *code) {
    int current = process_current();
    if (pid > 0) {
        if (pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
            g_processes[pid].parent != current) {
            return -10;
        }
        if (g_processes[pid].state == 3) {
            if (code) {
                *code = g_processes[pid].exit_code;
            }
            reap(pid);
            return pid;
        }
        return -11;
    }

    int any_child = 0;
    for (int i = 1; i < OA_PROCESS_MAX; i++) {
        if (g_processes[i].used && g_processes[i].parent == current) {
            any_child = 1;
            if (g_processes[i].state == 3) {
                if (code) {
                    *code = g_processes[i].exit_code;
                }
                reap(i);
                return i;
            }
        }
    }
    return any_child ? -11 : -10;
}

int process_block(oa_pid_t pid, oa_pid_t waiting_for) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        g_processes[pid].state != 1) {
        return -22;
    }
    g_processes[pid].state = 2;
    g_processes[pid].waiting_for = waiting_for;
    return 0;
}

int process_wake(oa_pid_t pid) {
    if (pid <= 0 || pid >= OA_PROCESS_MAX || !g_processes[pid].used ||
        g_processes[pid].state != 2) {
        return -22;
    }
    g_processes[pid].state = 1;
    g_processes[pid].waiting_for = 0;
    return 0;
}

int process_reap_orphans(void) {
    int count = 0;
    for (int i = 1; i < OA_PROCESS_MAX; i++) {
        if (g_processes[i].used && g_processes[i].state == 3 &&
            g_processes[i].parent == 0) {
            reap(i);
            count++;
        }
    }
    return count;
}
