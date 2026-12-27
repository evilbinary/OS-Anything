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
#include "context.h"
#include "cpu.h"
#include "pmm.h"
#include "string.h"
#include "timer.h"

#define OA_PAGE_SIZE 4096
#define OA_KERNEL_STACK_PAGES 2UL
#define OA_KERNEL_STACK_SIZE (OA_PAGE_SIZE * OA_KERNEL_STACK_PAGES)
#define OA_PROCESS_CPUS 4
#define OA_PROCESS_PENDING_CONTEXTS 128

typedef struct oa_process {
    oa_pid_t pid;
    int level;
    int uid;
    int state; /* 1 runnable, 2 blocked, 3 dead, 4 stopped */
    int exit_code;
    oa_pid_t parent;
    oa_pid_t waiting_for;
    int affinity;
    int cpu;
    int last_cpu;
    int kill_pending;
    int exec_restore_pending;
    unsigned long signal_pending;
    int signal_sender[OA_PROCESS_NSIG];
    unsigned long long cpu_ticks;
    unsigned long long start_ticks;
    unsigned long long wake_tick;
    unsigned long events;
    unsigned long wait_mask;
    oa_context_t context;
    void *aspace;
    void *kernel_stack;
    char name[OA_PROCESS_NAME_MAX];
    struct oa_process *next;
} oa_process_t;

#define OA_RETIRED_STACKS_PER_CPU 64

static oa_process_t *g_head;
static oa_process_t *g_free_procs;
static void *g_free_stacks;
/* Kernel stacks of reaped tasks are held per CPU until that CPU has entered
 * the kernel on another stack (or switched to its idle stack), so the stack
 * is never recycled while the exiting CPU is still returning through it. */
static void *g_retired_stacks[OA_PROCESS_CPUS][OA_RETIRED_STACKS_PER_CPU];
static unsigned int g_retired_stack_counts[OA_PROCESS_CPUS];
static oa_process_t *g_current[OA_PROCESS_CPUS];
static oa_context_t g_pending_contexts[OA_PROCESS_PENDING_CONTEXTS];
static int g_pending_context_count;
static int g_count;

static unsigned int current_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_PROCESS_CPUS ? id : 0;
}

static void defer_context_destroy(oa_context_t ctx) {
    if (!ctx) {
        return;
    }
    if (context_destroy(ctx) == OA_CONTEXT_EBUSY &&
        g_pending_context_count < OA_PROCESS_PENDING_CONTEXTS) {
        g_pending_contexts[g_pending_context_count++] = ctx;
    }
}

static void flush_pending_contexts(void) {
    int out = 0;
    for (int i = 0; i < g_pending_context_count; i++) {
        if (context_destroy(g_pending_contexts[i]) == OA_CONTEXT_EBUSY) {
            g_pending_contexts[out++] = g_pending_contexts[i];
        }
    }
    g_pending_context_count = out;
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

static void retire_stack(void *stack, int last_cpu) {
    if (!stack) {
        return;
    }
    if (last_cpu < 0 || last_cpu >= OA_PROCESS_CPUS) {
        free_stack(stack);
        return;
    }
    unsigned int count = g_retired_stack_counts[last_cpu];
    if (count >= OA_RETIRED_STACKS_PER_CPU) {
        return;
    }
    g_retired_stacks[last_cpu][count] = stack;
    g_retired_stack_counts[last_cpu] = count + 1;
}

static void flush_retired_stacks(void) {
    unsigned int cpu = current_slot();
    unsigned int count = g_retired_stack_counts[cpu];
    g_retired_stack_counts[cpu] = 0;
    for (unsigned int i = 0; i < count; i++) {
        void *stack = g_retired_stacks[cpu][i];
        g_retired_stacks[cpu][i] = 0;
        free_stack(stack);
    }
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
    if (p->context) {
        defer_context_destroy(p->context);
        p->context = 0;
    }
    if (p->kernel_stack) {
        retire_stack(p->kernel_stack, p->last_cpu);
        p->kernel_stack = 0;
    }
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->kill_pending = 0;
    free_process(p);
}

int process_init(void) {
    int rc = context_init();
    if (rc != OA_CONTEXT_OK && rc != OA_CONTEXT_EBUSY) {
        return rc;
    }
    context_set_aspace_switch((oa_context_aspace_switch_t)aspace_switch);
    g_head = 0;
    g_free_procs = 0;
    g_free_stacks = 0;
    for (unsigned int i = 0; i < OA_PROCESS_CPUS; i++) {
        g_current[i] = 0;
    }
    g_pending_context_count = 0;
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
    oa_context_t context = 0;
    int rc = context_create_user(entry, arg, user_stack_top, kernel_stack,
                                 kernel_stack_size, 0,
                                 OA_CONTEXT_FLAG_USER | OA_CONTEXT_FLAG_FPU,
                                 &context);
    if (rc != OA_CONTEXT_OK) {
        free_process(p);
        return rc;
    }
    p->pid = alloc_pid();
    p->level = OA_PROCESS_LEVEL_KERNEL;
    p->uid = 0;
    p->state = 1;
    p->parent = process_current();
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->cpu_ticks = 0;
    p->start_ticks = timer_ticks();
    p->context = context;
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
        if (p) {
            free_process(p);
        }
        return -12;
    }
    oa_context_t context = 0;
    int rc = context_create_user(entry, arg, user_stack_top, stack,
                                 OA_KERNEL_STACK_SIZE, aspace,
                                 OA_CONTEXT_FLAG_USER | OA_CONTEXT_FLAG_FPU |
                                     OA_CONTEXT_FLAG_ASPACE,
                                 &context);
    if (rc != OA_CONTEXT_OK) {
        free_stack(stack);
        free_process(p);
        return rc;
    }
    p->pid = alloc_pid();
    p->level = OA_PROCESS_LEVEL_USER;
    p->uid = 0;
    p->state = 1;
    p->parent = process_current();
    p->affinity = -1;
    p->cpu = -1;
    p->last_cpu = -1;
    p->cpu_ticks = 0;
    p->start_ticks = timer_ticks();
    p->aspace = aspace;
    p->kernel_stack = stack;
    p->context = context;
    link_process(p);
    return p->pid;
}

void *process_frame(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p && p->context ? context_frame(p->context) : 0;
}

struct oa_context *process_context(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->context : 0;
}

int process_set_result(oa_pid_t pid, unsigned long value) {
    oa_process_t *p = find_process(pid);
    if (!p || !p->context) {
        return -22;
    }
    return context_set_reg(p->context, OA_CONTEXT_REG_RETURN, value) ==
                   OA_CONTEXT_OK
               ? 0
               : -22;
}

int process_set_user_args(oa_pid_t pid,
                          unsigned long argc,
                          unsigned long argv,
                          unsigned long envp) {
    oa_process_t *p = find_process(pid);
    if (!p || !p->context) {
        return -22;
    }
    if (context_set_reg(p->context, OA_CONTEXT_REG_ARG0, argc) !=
            OA_CONTEXT_OK ||
        context_set_reg(p->context, OA_CONTEXT_REG_ARG1, argv) !=
            OA_CONTEXT_OK ||
        context_set_reg(p->context, OA_CONTEXT_REG_ARG2, envp) !=
            OA_CONTEXT_OK) {
        return -22;
    }
    return 0;
}

oa_pid_t process_fork(oa_pid_t parent, void *aspace) {
    oa_process_t *parent_process = find_process(parent);
    if (!parent_process || !parent_process->context || !aspace) {
        return -22;
    }
    void *stack = alloc_stack();
    oa_process_t *p = alloc_process();
    if (!stack || !p) {
        free_stack(stack);
        if (p) {
            free_process(p);
        }
        return -12;
    }
    oa_context_t context = 0;
    int rc = context_clone(parent_process->context, stack,
                           OA_KERNEL_STACK_SIZE, aspace, &context);
    if (rc != OA_CONTEXT_OK) {
        free_stack(stack);
        free_process(p);
        return rc;
    }

    p->pid = alloc_pid();
    p->level = parent_process->level;
    p->uid = parent_process->uid;
    p->state = 1;
    p->parent = parent;
    p->affinity = parent_process->affinity;
    p->cpu = -1;
    p->last_cpu = -1;
    p->cpu_ticks = 0;
    p->start_ticks = timer_ticks();
    p->aspace = aspace;
    p->kernel_stack = stack;
    p->context = context;
    memcpy(p->name, parent_process->name, sizeof(p->name));
    link_process(p);
    return p->pid;
}

int process_set_frame(oa_pid_t pid, void *frame) {
    oa_process_t *p = find_process(pid);
    if (!p || !p->context || !frame) {
        return -22;
    }
    return context_bind_frame(p->context, frame) == OA_CONTEXT_OK ? 0 : -22;
}

int process_set_aspace(oa_pid_t pid, void *space) {
    oa_process_t *p = find_process(pid);
    if (!p || !space) {
        return -22;
    }
    p->aspace = space;
    if (p->context) {
        context_bind_aspace(p->context, space);
    }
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
        if (p->context) {
            context_set_reg(p->context, OA_CONTEXT_REG_RETURN, ready);
        }
    }
    return 0;
}

oa_pid_t process_current(void) {
    oa_process_t *p = g_current[current_slot()];
    return p ? p->pid : 0;
}

void process_account_tick(void) {
    oa_process_t *p = g_current[current_slot()];
    if (p && p->state == 1) {
        p->cpu_ticks++;
    }
}

int process_set_current(oa_pid_t pid) {
    unsigned int slot = current_slot();
    oa_process_t *old = g_current[slot];
    if (old && old->cpu == (int)slot) {
        old->cpu = -1;
    }
    if (pid == 0) {
        g_current[slot] = 0;
        context_deactivate();
        flush_pending_contexts();
        return 0;
    }
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    if (old != p && p->context && !context_activate(p->context)) {
        g_current[slot] = old;
        if (old) {
            old->cpu = (int)slot;
        }
        return -22;
    }
    g_current[slot] = p;
    p->cpu = (int)slot;
    p->last_cpu = (int)slot;
    flush_pending_contexts();
    return 0;
}

void *process_switch_to(oa_pid_t pid) {
    if (process_set_current(pid) != 0) {
        return 0;
    }
    return process_frame(pid);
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
    info->cpu_ticks = p->cpu_ticks;
    info->start_ticks = p->start_ticks;
    info->uid = p->uid < 0 ? 0U : (unsigned int)p->uid;
    strncpy(info->name, p->name, OA_PROCESS_NAME_MAX - 1);
    info->name[OA_PROCESS_NAME_MAX - 1] = 0;
    return 0;
}

int process_uid(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    return p ? p->uid : -1;
}

int process_set_uid(oa_pid_t pid, int uid) {
    oa_process_t *p = find_process(pid);
    if (!p || uid < 0) {
        return -22;
    }
    p->uid = uid;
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
    /* waiting_for == 0 means the parent is blocked on IPC, notify, events
     * or sleep, not waiting for a child.  Negative means wait-any. */
    if (parent->waiting_for == 0) {
        return 0;
    }
    if (parent->waiting_for > 0 && parent->waiting_for != child) {
        return 0;
    }
    parent->state = 1;
    parent->waiting_for = 0;
    if (parent->context) {
        context_set_reg(parent->context, OA_CONTEXT_REG_RETURN,
                        (unsigned long)code);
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
    p->signal_pending = 0;
    p->exec_restore_pending = 0;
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

static int signal_max(void) {
    int max = (int)(sizeof(unsigned long) * 8);
    return max > OA_PROCESS_NSIG ? OA_PROCESS_NSIG : max;
}

int process_signal_send(oa_pid_t pid, int sig, int sender) {
    if (sig <= 0 || sig > signal_max()) {
        return -22;
    }
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -3;
    }
    if (p->state == 3) {
        return 0;
    }
    unsigned long bit = 1UL << (sig - 1);
    p->signal_sender[sig - 1] = sender;
    p->signal_pending |= bit;
    return 0;
}

int process_signal_take(oa_pid_t pid, unsigned long mask,
                        int *sig, int *sender) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -3;
    }
    int max = signal_max();
    for (int i = 0; i < max; i++) {
        unsigned long bit = 1UL << i;
        if ((p->signal_pending & mask & bit) == 0) {
            continue;
        }
        p->signal_pending &= ~bit;
        if (sig) {
            *sig = i + 1;
        }
        if (sender) {
            *sender = p->signal_sender[i];
        }
        p->signal_sender[i] = 0;
        return 0;
    }
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    return 0;
}

int process_signal_clear(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    p->signal_pending = 0;
    for (int i = 0; i < OA_PROCESS_NSIG; i++) {
        p->signal_sender[i] = 0;
    }
    return 0;
}

int process_mark_exec(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return -22;
    }
    p->exec_restore_pending = 1;
    return 0;
}

int process_take_exec(oa_pid_t pid) {
    oa_process_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    int pending = p->exec_restore_pending;
    p->exec_restore_pending = 0;
    return pending;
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
    p->wake_tick = 0;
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
    p->wake_tick = 0;
    return 0;
}

int process_sleep_ticks(oa_pid_t pid, unsigned long long ticks) {
    oa_process_t *p = find_process(pid);
    if (!p || p->state != 1 || ticks == 0) {
        return -22;
    }
    unsigned long long now = timer_ticks();
    p->state = 2;
    p->waiting_for = 0;
    p->wait_mask = 0;
    p->wake_tick = now + ticks;
    if (p->wake_tick == 0) {
        p->wake_tick = 1;
    }
    return 0;
}

int process_wake_expired(unsigned long long now_ticks) {
    int woke = 0;
    for (oa_process_t *p = g_head; p; p = p->next) {
        if (p->state == 2 && p->wake_tick != 0 &&
            now_ticks >= p->wake_tick) {
            if (process_wake(p->pid) == 0) {
                woke++;
            }
        }
    }
    return woke;
}

int process_reap_orphans(void) {
    flush_retired_stacks();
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
