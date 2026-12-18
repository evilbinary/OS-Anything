/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * Dynamic process table.  Descriptors and kernel stacks are allocated from
 * PMM pages and recycled through free lists; there is no fixed process count.
 */

#include "process.h"
#include "aspace.h"
#include "cpu.h"
#include "exception.h"
#include "pmm.h"
#include "string.h"

#define OA_PAGE_SIZE 4096
#define OA_KERNEL_STACK_PAGES 2UL
#define OA_KERNEL_STACK_SIZE (OA_PAGE_SIZE * OA_KERNEL_STACK_PAGES)
#define OA_PROCESS_CPUS 4

typedef struct oa_process {
    oa_pid_t pid;
    int level;
    int state; /* 1 runnable, 2 blocked, 3 dead, 4 stopped */
    int exit_code;
    oa_pid_t parent;
    oa_pid_t waiting_for;
    int affinity;
    int cpu;
    int last_cpu;
    int kill_pending;
    unsigned long events;
    unsigned long wait_mask;
    void *frame;
    void *aspace;
    void *kernel_stack;
    char name[OA_PROCESS_NAME_MAX];
    struct oa_process *next;
} oa_process_t;

static oa_process_t *g_head;
static oa_process_t *g_free_procs;
static void *g_free_stacks;
static oa_process_t *g_current[OA_PROCESS_CPUS];
static int g_count;

static unsigned int current_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_PROCESS_CPUS ? id : 0;
}

static oa_process_t *find_process(oa_pid_t pid) {
    for (oa_process_t *p = g_head; p; p = p->next) {
        if (p->pid == pid) {
            return p;
        }
    }
    return 0;
}

static void *alloc_page(void) {
    void *page = pmm_alloc();
    if (page) {
        memset(page, 0, OA_PAGE_SIZE);
    }
    return page;
}

static void *alloc_stack(void) {
    void *stack = g_free_stacks;
    if (stack) {
        g_free_stacks = *(void **)stack;
    } else {
        stack = pmm_alloc_contiguous(OA_KERNEL_STACK_PAGES);
    }
    if (stack) {
        memset(stack, 0, OA_KERNEL_STACK_SIZE);
    }
    return stack;
}

static void free_stack(void *stack) {
    if (!stack) {
        return;
    }
    *(void **)stack = g_free_stacks;
    g_free_stacks = stack;
}

static oa_process_t *alloc_process(void) {
    oa_process_t *p = g_free_procs;
    if (p) {
        g_free_procs = p->next;
        memset(p, 0, OA_PAGE_SIZE);
        return p;
    }
    return alloc_page();
}

static void free_process(oa_process_t *p) {
    if (!p) {
        return;
    }
    free_stack(p->kernel_stack);
    p->kernel_stack = 0;
    p->next = g_free_procs;
    g_free_procs = p;
}

static oa_pid_t alloc_pid(void) {
    for (oa_pid_t pid = 1; pid > 0; pid++) {
        if (!find_process(pid)) {
            return pid;
        }
    }
    return 0;
}

static void link_process(oa_process_t *p) {
    p->next = g_head;
    g_head = p;
    g_count++;
}

static void reap_process(oa_process_t *p) {
    oa_process_t **link = &g_head;
    while (*link && *link != p) {
        link = &(*link)->next;
    }
    if (*link != p) {
        return;
    }
    *link = p->next;
    g_count--;
    for (unsigned int cpu = 0; cpu < OA_PROCESS_CPUS; cpu++) {
        if (g_current[cpu] == p) {
            g_current[cpu] = 0;
        }
    }
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->kill_pending = 0;
    free_process(p);
}

int process_init(void) {
    g_head = 0;
    g_free_procs = 0;
    g_free_stacks = 0;
    for (unsigned int i = 0; i < OA_PROCESS_CPUS; i++) {
        g_current[i] = 0;
    }
    g_count = 0;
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
    oa_process_t *p = alloc_process();
    if (!p) {
        return -12;
    }
    p->pid = alloc_pid();
    p->level = OA_PROCESS_LEVEL_KERNEL;
    p->state = 1;
    p->parent = process_current();
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->frame = exception_frame_create_user(entry,
                                           arg,
                                           kernel_stack,
                                           kernel_stack_size,
                                           user_stack_top,
                                           0);
    p->kernel_stack = 0;
    link_process(p);
    return p->pid;
}

oa_pid_t process_create_user(void (*entry)(void *),
                             void *arg,
                             void *user_stack_top,
                             void *aspace) {
    if (!entry || !user_stack_top || !aspace) {
        return -22;
    }
    void *stack = alloc_stack();
    oa_process_t *p = alloc_process();
    if (!stack || !p) {
        free_stack(stack);
        free_process(p);
        return -12;
    }
    p->pid = alloc_pid();
    p->level = OA_PROCESS_LEVEL_USER;
    p->state = 1;
    p->parent = process_current();
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->aspace = aspace;
    p->kernel_stack = stack;
    p->frame = exception_frame_create_user(entry,
                                           arg,
                                           stack,
                                           OA_KERNEL_STACK_SIZE,
                                           user_stack_top,
                                           0);
    link_process(p);
    return p->pid;
}

void *process_frame(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->frame : 0;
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
    oa_process_t *parent_process = find_process(parent);
    if (!parent_process || !parent_process->frame || !aspace) {
        return -22;
    }
    void *stack = alloc_stack();
    oa_process_t *p = alloc_process();
    if (!stack || !p) {
        free_stack(stack);
        free_process(p);
        return -12;
    }
    unsigned long top = (unsigned long)stack + OA_KERNEL_STACK_SIZE;
    unsigned long *frame = (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);
    memcpy(frame, parent_process->frame, OA_EXCEPTION_FRAME_SIZE);
    frame[0] = 0;

    p->pid = alloc_pid();
    p->level = parent_process->level;
    p->state = 1;
    p->parent = parent;
    p->affinity = parent_process->affinity;
    p->cpu = -1;
    p->last_cpu = -1;
    p->aspace = aspace;
    p->kernel_stack = stack;
    p->frame = frame;
    memcpy(p->name, parent_process->name, sizeof(p->name));
    link_process(p);
    return p->pid;
}

int process_set_frame(oa_pid_t pid, void *frame) {
    oa_process_t *p = find_process(pid);
    if (!p || !frame) {
        return -22;
    }
    p->frame = frame;
    return 0;
}

int process_set_aspace(oa_pid_t pid, void *space) {
    oa_process_t *p = find_process(pid);
    if (!p || !space) {
        return -22;
    }
    p->aspace = space;
    return 0;
}

void *process_aspace(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->aspace : 0;
}

oa_pid_t process_first(void) {
    return g_head ? g_head->pid : 0;
}

oa_pid_t process_next(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p && p->next ? p->next->pid : 0;
}

int process_set_wait_mask(oa_pid_t pid, unsigned long mask) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    p->wait_mask = mask;
    return 0;
}

unsigned long process_take_events(oa_pid_t pid, unsigned long mask) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    unsigned long ready = p->events & mask;
    p->events &= ~mask;
    return ready;
}

int process_raise_event(oa_pid_t pid, unsigned long bits) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    p->events |= bits;
    if (p->state == 2 && p->wait_mask != 0 &&
        (p->events & p->wait_mask) != 0) {
        unsigned long ready = p->events & p->wait_mask;
        p->events &= ~ready;
        p->wait_mask = 0;
        p->state = 1;
        p->waiting_for = 0;
        if (p->frame) {
            ((unsigned long *)p->frame)[0] = ready;
        }
    }
    return 0;
}

oa_pid_t process_current(void) {
    oa_process_t *p = g_current[current_slot()];
    return p ? p->pid : 0;
}

int process_set_current(oa_pid_t pid) {
    unsigned int slot = current_slot();
    oa_process_t *old = g_current[slot];
    if (old && old->cpu == (int)slot) {
        old->cpu = -1;
    }
    if (pid == 0) {
        g_current[slot] = 0;
        return 0;
    }
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    g_current[slot] = p;
    p->cpu = (int)slot;
    p->last_cpu = (int)slot;
    return 0;
}

int process_count(void) {
    return g_count;
}

int process_info(oa_pid_t pid, oa_process_info_t *info) {
    oa_process_t *p = find_process(pid);
    if (!info || !p) {
        return -22;
    }
    info->pid = p->pid;
    info->parent = p->parent;
    info->level = p->level;
    info->state = p->state;
    info->cpu = p->cpu >= 0 ? p->cpu : p->last_cpu;
    info->exit_code = p->exit_code;
    info->mem_bytes = p->aspace
                          ? aspace_memory_bytes((oa_aspace_t)p->aspace)
                          : 0;
    strncpy(info->name, p->name, OA_PROCESS_NAME_MAX - 1);
    info->name[OA_PROCESS_NAME_MAX - 1] = 0;
    return 0;
}

int process_set_name(oa_pid_t pid, const char *name) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    strncpy(p->name, name ? name : "", OA_PROCESS_NAME_MAX - 1);
    p->name[OA_PROCESS_NAME_MAX - 1] = 0;
    return 0;
}

const char *process_name(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->name : "";
}

static int wake_parent(oa_pid_t child, int code) {
    oa_process_t *p = find_process(child);
    if (!p) {
        return 0;
    }
    oa_process_t *parent = find_process(p->parent);
    if (!parent || parent->state != 2) {
        return 0;
    }
    if (parent->waiting_for != 0 && parent->waiting_for != child) {
        return 0;
    }
    parent->state = 1;
    parent->waiting_for = 0;
    if (parent->frame) {
        ((unsigned long *)parent->frame)[0] = (unsigned long)code;
    }
    return 1;
}

int process_exit(oa_pid_t pid, int code) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    for (oa_process_t *q = g_head; q; q = q->next) {
        if (q != p && q->parent == pid) {
            q->parent = 0;
        }
    }
    p->state = 3;
    p->exit_code = code;
    if (wake_parent(pid, code)) {
        reap_process(p);
    }
    return 0;
}

oa_pid_t process_next_runnable(oa_pid_t current) {
    if (!g_head) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    oa_process_t *cur = find_process(current);
    oa_process_t *start = cur && cur->next ? cur->next : g_head;
    oa_process_t *p = start;
    do {
        if (process_is_available(p->pid) && p->cpu != (int)cpu) {
            return p->pid;
        }
        p = p->next ? p->next : g_head;
    } while (p != start);
    return 0;
}

int process_exit_code(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 3) {
        return -22;
    }
    return p->exit_code;
}

int process_is_runnable(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p && p->state == 1;
}

int process_is_available(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 1) {
        return 0;
    }
    if (p->kill_pending) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    if (p->cpu >= 0 && p->cpu != (int)cpu) {
        return 0;
    }
    if (p->affinity < 0) {
        return cpu == 0;
    }
    return (unsigned int)p->affinity == cpu;
}

int process_affinity(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->affinity : -22;
}

int process_mark_kill(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    p->kill_pending = 1;
    return 0;
}

int process_kill_pending(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->kill_pending : 0;
}

int process_running_cpu(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->cpu : -1;
}

int process_set_affinity(oa_pid_t pid, int cpu) {
    oa_process_t *p = find_process(pid);
    if (!p || cpu < -1 || cpu >= OA_PROCESS_CPUS) {
        return -22;
    }
    p->affinity = cpu;
    return 0;
}

int process_is_blocked(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p && p->state == 2;
}

int process_is_stopped(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p && p->state == 4;
}

int process_stop(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 1) {
        return -22;
    }
    p->state = 4;
    p->waiting_for = 0;
    return 0;
}

int process_continue(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    if (p->state == 4) {
        p->state = 1;
    }
    return 0;
}

oa_pid_t process_wait(oa_pid_t pid, int *code) {
    if (pid > 0) {
        oa_process_t *p = find_process(pid);
        if (!p || p->state != 3) {
            return 0;
        }
        if (code) {
            *code = p->exit_code;
        }
        reap_process(p);
        return pid;
    }
    for (oa_process_t *p = g_head; p; p = p->next) {
        if (p->state == 3) {
            oa_pid_t found = p->pid;
            if (code) {
                *code = p->exit_code;
            }
            reap_process(p);
            return found;
        }
    }
    return 0;
}

int process_set_parent(oa_pid_t pid, oa_pid_t parent) {
    oa_process_t *p = find_process(pid);
    if (!p || (parent != 0 && !find_process(parent))) {
        return -22;
    }
    p->parent = parent;
    return 0;
}

int process_try_wait(oa_pid_t pid, int *code) {
    oa_pid_t current = process_current();
    if (pid > 0) {
        oa_process_t *p = find_process(pid);
        if (!p || p->parent != current) {
            return -10;
        }
        if (p->state == 3) {
            if (code) {
                *code = p->exit_code;
            }
            reap_process(p);
            return pid;
        }
        return -11;
    }

    int any_child = 0;
    for (oa_process_t *p = g_head; p; p = p->next) {
        if (p->parent == current) {
            any_child = 1;
            if (p->state == 3) {
                oa_pid_t found = p->pid;
                if (code) {
                    *code = p->exit_code;
                }
                reap_process(p);
                return found;
            }
        }
    }
    return any_child ? -11 : -10;
}

int process_block(oa_pid_t pid, oa_pid_t waiting_for) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 1) {
        return -22;
    }
    p->state = 2;
    p->waiting_for = waiting_for;
    return 0;
}

int process_wake(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 2) {
        return -22;
    }
    p->state = 1;
    p->waiting_for = 0;
    p->wait_mask = 0;
    return 0;
}

int process_reap_orphans(void) {
    int count = 0;
    oa_process_t *p = g_head;
    while (p) {
        oa_process_t *next = p->next;
        if (p->state == 3 && p->parent == 0) {
            reap_process(p);
            count++;
        }
        p = next;
    }
    return count;
}
