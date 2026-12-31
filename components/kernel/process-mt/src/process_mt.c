/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Multi-threaded process layer built on thread.v1.  A process owns a PID
 * (also used as the thread-group TGID), process metadata and an optional
 * address space; all execution state (context, stack, TLS, trap frame) lives
 * in the thread table.  The legacy process component is left untouched.
 */

#include "process_mt.h"
#include "thread.h"
#include "context.h"
#include "aspace.h"
#include "cpu.h"
#include "pmm.h"
#include "string.h"
#include "timer.h"

#define OA_PAGE_SIZE 4096UL
#define OA_PROCESS_MT_CPUS 8

#define OA_PROCESS_MT_STATE_RUNNABLE 1
#define OA_PROCESS_MT_STATE_BLOCKED 2
#define OA_PROCESS_MT_STATE_DEAD 3
#define OA_PROCESS_MT_STATE_STOPPED 4

#define OA_PROCESS_MT_WAITERS 32

enum {
    OA_PROCESS_MT_WAITER_NONE = 0,
    OA_PROCESS_MT_WAITER_THREAD = 1,
    OA_PROCESS_MT_WAITER_PROCESS = 2,
};

typedef struct oa_process_mt_waiter {
    int used;
    int kind;
    oa_tid_t waiter_tid;
    oa_tid_t target_tid;
    process_mt_pid_t target_pid;
    process_mt_pid_t waiter_pid;
} oa_process_mt_waiter_t;

typedef struct oa_process {
    process_mt_pid_t pid;
    oa_tid_t main_tid;
    process_mt_pid_t parent;
    process_mt_pid_t pgid;
    process_mt_pid_t sid;
    int level;
    int state;
    int exit_code;
    process_mt_pid_t waiting_for;
    int affinity;
    unsigned int uid;
    int kill_pending;
    int nocldwait;
    int stop_signal;
    int stop_reported;
    int continued_event;
    int exec_restore_pending;
    int cleanup_done;
    unsigned long long cpu_ticks;
    unsigned long long start_ticks;
    unsigned long long wake_tick;
    unsigned long events;
    unsigned long wait_mask;
    void *aspace;
    char name[OA_PROCESS_MT_NAME_MAX];
    struct oa_process *next;
} process_mt_t;

static process_mt_t *g_head;
static process_mt_t *g_free_processes;
static int g_count;
static oa_process_mt_waiter_t g_waiters[OA_PROCESS_MT_WAITERS];
#define OA_PROCESS_MT_CLEANUP_HOOKS 8
static process_mt_cleanup_hook_t g_cleanup_hook;
static process_mt_cleanup_hook_t
    g_cleanup_hooks[OA_PROCESS_MT_CLEANUP_HOOKS];
#define OA_PROCESS_MT_LIFECYCLE_HOOKS 8
static process_mt_lifecycle_hook_t
    g_lifecycle_hooks[OA_PROCESS_MT_LIFECYCLE_HOOKS];

int process_mt_set_cleanup_hook(process_mt_cleanup_hook_t fn) {
    g_cleanup_hook = fn;
    return 0;
}

int process_mt_add_lifecycle_hook(process_mt_lifecycle_hook_t fn) {
    if (!fn) {
        return OA_PROCESS_MT_EINVAL;
    }
    for (int i = 0; i < OA_PROCESS_MT_LIFECYCLE_HOOKS; i++) {
        if (g_lifecycle_hooks[i] == fn) {
            return 0;
        }
    }
    for (int i = 0; i < OA_PROCESS_MT_LIFECYCLE_HOOKS; i++) {
        if (!g_lifecycle_hooks[i]) {
            g_lifecycle_hooks[i] = fn;
            return 0;
        }
    }
    return OA_PROCESS_MT_EAGAIN;
}

static int dispatch_lifecycle(process_mt_event_t *ev) {
    for (int i = 0; i < OA_PROCESS_MT_LIFECYCLE_HOOKS; i++) {
        if (g_lifecycle_hooks[i]) {
            int rc = g_lifecycle_hooks[i](ev);
            if (rc != 0) {
                return rc;
            }
        }
    }
    return 0;
}

static int notify_lifecycle(process_mt_event_type_t type,
                            process_mt_pid_t pid,
                            process_mt_pid_t parent,
                            process_mt_tid_t tid,
                            process_mt_tid_t parent_tid,
                            int code) {
    process_mt_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.pid = pid;
    ev.parent = parent;
    ev.tid = tid;
    ev.parent_tid = parent_tid;
    ev.code = code;
    ev.nocldwait = 0;
    return dispatch_lifecycle(&ev);
}

int process_mt_add_cleanup_hook(process_mt_cleanup_hook_t fn) {
    if (!fn) {
        return OA_PROCESS_MT_EINVAL;
    }
    for (int i = 0; i < OA_PROCESS_MT_CLEANUP_HOOKS; i++) {
        if (g_cleanup_hooks[i] == fn) {
            return 0;
        }
    }
    for (int i = 0; i < OA_PROCESS_MT_CLEANUP_HOOKS; i++) {
        if (!g_cleanup_hooks[i]) {
            g_cleanup_hooks[i] = fn;
            return 0;
        }
    }
    return OA_PROCESS_MT_EAGAIN;
}

static void notify_cleanup(process_mt_t *p) {
    if (!p || p->cleanup_done) {
        return;
    }
    p->cleanup_done = 1;
    if (g_cleanup_hook) {
        g_cleanup_hook(p->pid);
    }
    for (int i = 0; i < OA_PROCESS_MT_CLEANUP_HOOKS; i++) {
        if (g_cleanup_hooks[i]) {
            g_cleanup_hooks[i](p->pid);
        }
    }
}

static process_mt_t *find_process(process_mt_pid_t pid) {
    for (process_mt_t *p = g_head; p; p = p->next) {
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

static process_mt_t *alloc_process(void) {
    process_mt_t *p = g_free_processes;
    if (p) {
        g_free_processes = p->next;
        memset(p, 0, OA_PAGE_SIZE);
        return p;
    }
    return (process_mt_t *)alloc_page();
}

static void free_process(process_mt_t *p) {
    if (!p) {
        return;
    }
    p->next = g_free_processes;
    g_free_processes = p;
}

static process_mt_pid_t alloc_pid(void) {
    for (process_mt_pid_t pid = 1; pid > 0; pid++) {
        if (!find_process(pid)) {
            return pid;
        }
    }
    return 0;
}

static void link_process(process_mt_t *p) {
    p->next = g_head;
    g_head = p;
    g_count++;
}

static void unlink_process(process_mt_t *p) {
    process_mt_t **link = &g_head;
    while (*link && *link != p) {
        link = &(*link)->next;
    }
    if (*link == p) {
        *link = p->next;
        g_count--;
    }
}

static oa_tid_t current_tid_of_process(process_mt_pid_t pid) {
    oa_tid_t tid = thread_current();
    if (tid <= 0) {
        return 0;
    }
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK || info.tgid != pid) {
        return 0;
    }
    return tid;
}

static oa_tid_t active_tid(const process_mt_t *p) {
    if (!p) {
        return 0;
    }
    oa_tid_t tid = current_tid_of_process(p->pid);
    return tid > 0 ? tid : p->main_tid;
}

static void scan_threads(process_mt_pid_t pid, int *live, int *runnable,
                         int *blocked) {
    int live_count = 0;
    int runnable_count = 0;
    int blocked_count = 0;
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK ||
            info.tgid != pid) {
            continue;
        }
        if (info.state != OA_THREAD_STATE_EXITED) {
            live_count++;
            if (info.state == OA_THREAD_STATE_RUNNABLE) {
                runnable_count++;
            } else if (info.state == OA_THREAD_STATE_BLOCKED) {
                blocked_count++;
            }
        }
    }
    if (live) {
        *live = live_count;
    }
    if (runnable) {
        *runnable = runnable_count;
    }
    if (blocked) {
        *blocked = blocked_count;
    }
}

static int process_mt_effective_state(process_mt_t *p) {
    if (!p) {
        return 0;
    }
    if (p->state == OA_PROCESS_MT_STATE_DEAD) {
        return OA_PROCESS_MT_STATE_DEAD;
    }
    if (p->state == OA_PROCESS_MT_STATE_STOPPED) {
        return OA_PROCESS_MT_STATE_STOPPED;
    }
    if (p->state == OA_PROCESS_MT_STATE_BLOCKED) {
        return OA_PROCESS_MT_STATE_BLOCKED;
    }
    int live = 0;
    int runnable = 0;
    int blocked = 0;
    scan_threads(p->pid, &live, &runnable, &blocked);
    if (live == 0) {
        return OA_PROCESS_MT_STATE_DEAD;
    }
    if (runnable > 0) {
        return OA_PROCESS_MT_STATE_RUNNABLE;
    }
    if (blocked > 0) {
        return OA_PROCESS_MT_STATE_BLOCKED;
    }
    return OA_PROCESS_MT_STATE_RUNNABLE;
}

static int sync_process_state(process_mt_t *p) {
    int state = process_mt_effective_state(p);
    if (p && state == OA_PROCESS_MT_STATE_DEAD &&
        p->state == OA_PROCESS_MT_STATE_RUNNABLE) {
        p->state = OA_PROCESS_MT_STATE_DEAD;
        oa_thread_info_t info;
        if (p->main_tid > 0 &&
            thread_info(p->main_tid, &info) == OA_THREAD_OK) {
            p->exit_code = info.exit_code;
        }
    }
    return state;
}

static void block_threads_of(process_mt_pid_t pid) {
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == pid && info.state == OA_THREAD_STATE_RUNNABLE) {
            (void)thread_block(tid);
        }
    }
}

static void wake_threads_of(process_mt_pid_t pid) {
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == pid && info.state == OA_THREAD_STATE_BLOCKED) {
            (void)thread_wake(tid);
        }
    }
}

static oa_tid_t find_thread_of_process(process_mt_pid_t pid) {
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == pid) {
            return tid;
        }
    }
    return 0;
}

static int try_reap_process(process_mt_t *p) {
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    oa_tid_t cur = thread_current();
    if (cur > 0) {
        oa_thread_info_t info;
        if (thread_info(cur, &info) == OA_THREAD_OK &&
            info.tgid == p->pid) {
            return OA_PROCESS_MT_EBUSY;
        }
    }
    for (;;) {
        oa_tid_t tid = find_thread_of_process(p->pid);
        if (tid <= 0) {
            break;
        }
        int rc = thread_join(tid, 0);
        if (rc == OA_THREAD_EAGAIN) {
            return OA_PROCESS_MT_EAGAIN;
        }
        if (rc != OA_THREAD_OK) {
            (void)thread_reap();
            if (find_thread_of_process(p->pid) == tid) {
                return OA_PROCESS_MT_EBUSY;
            }
        }
    }
    unlink_process(p);
    if (p->aspace) {
        (void)aspace_destroy((oa_aspace_t)p->aspace);
        p->aspace = 0;
    }
    free_process(p);
    return 0;
}

static oa_tid_t select_thread_for_process(process_mt_t *p) {
    if (!p) {
        return 0;
    }
    oa_tid_t cur = current_tid_of_process(p->pid);
    if (cur > 0 && thread_is_runnable(cur)) {
        return cur;
    }
    if (p->main_tid > 0 && thread_is_runnable(p->main_tid)) {
        return p->main_tid;
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == p->pid && info.state == OA_THREAD_STATE_RUNNABLE) {
            return tid;
        }
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == p->pid && info.state != OA_THREAD_STATE_EXITED) {
            return tid;
        }
    }
    return 0;
}

static int wake_parent(process_mt_pid_t child, int code) {
    process_mt_t *p = find_process(child);
    if (!p) {
        return 0;
    }
    process_mt_t *parent = find_process(p->parent);
    if (!parent || parent->state != OA_PROCESS_MT_STATE_BLOCKED) {
        return 0;
    }
    if (parent->waiting_for != 0 && parent->waiting_for != child) {
        return 0;
    }
    parent->state = OA_PROCESS_MT_STATE_RUNNABLE;
    parent->waiting_for = 0;
    wake_threads_of(parent->pid);
    oa_tid_t ptid = active_tid(parent);
    if (ptid > 0) {
        (void)thread_set_result(ptid, (unsigned long)code);
    }
    return 1;
}

static void clear_waiter(oa_tid_t waiter_tid) {
    for (int i = 0; i < OA_PROCESS_MT_WAITERS; i++) {
        if (g_waiters[i].used && g_waiters[i].waiter_tid == waiter_tid) {
            memset(&g_waiters[i], 0, sizeof(g_waiters[i]));
        }
    }
}

static int register_waiter(int kind, oa_tid_t waiter_tid,
                           oa_tid_t target_tid,
                           process_mt_pid_t target_pid,
                           process_mt_pid_t waiter_pid) {
    for (int i = 0; i < OA_PROCESS_MT_WAITERS; i++) {
        if (g_waiters[i].used) {
            continue;
        }
        g_waiters[i].used = 1;
        g_waiters[i].kind = kind;
        g_waiters[i].waiter_tid = waiter_tid;
        g_waiters[i].target_tid = target_tid;
        g_waiters[i].target_pid = target_pid;
        g_waiters[i].waiter_pid = waiter_pid;
        return 0;
    }
    return -1;
}

static void wake_waiter_slot(oa_process_mt_waiter_t *slot) {
    oa_tid_t tid = slot->waiter_tid;
    memset(slot, 0, sizeof(*slot));
    if (tid > 0) {
        (void)thread_wake(tid);
    }
}

static void wake_thread_waiters(oa_tid_t target_tid) {
    for (int i = 0; i < OA_PROCESS_MT_WAITERS; i++) {
        if (g_waiters[i].used &&
            g_waiters[i].kind == OA_PROCESS_MT_WAITER_THREAD &&
            g_waiters[i].target_tid == target_tid) {
            wake_waiter_slot(&g_waiters[i]);
        }
    }
}

static void wake_process_thread_waiters(process_mt_pid_t target_pid) {
    for (int i = 0; i < OA_PROCESS_MT_WAITERS; i++) {
        if (!g_waiters[i].used ||
            g_waiters[i].kind != OA_PROCESS_MT_WAITER_THREAD) {
            continue;
        }
        oa_thread_info_t info;
        if (thread_info(g_waiters[i].target_tid, &info) == OA_THREAD_OK &&
            info.tgid == target_pid) {
            wake_waiter_slot(&g_waiters[i]);
        }
    }
}

static void wake_process_waiters(process_mt_pid_t target_pid,
                                 process_mt_pid_t parent_pid) {
    for (int i = 0; i < OA_PROCESS_MT_WAITERS; i++) {
        if (!g_waiters[i].used ||
            g_waiters[i].kind != OA_PROCESS_MT_WAITER_PROCESS) {
            continue;
        }
        if (g_waiters[i].target_pid == target_pid ||
            (g_waiters[i].target_pid == 0 &&
             g_waiters[i].waiter_pid == parent_pid)) {
            wake_waiter_slot(&g_waiters[i]);
        }
    }
}

static int has_child_process(process_mt_pid_t parent_pid) {
    for (process_mt_t *p = g_head; p; p = p->next) {
        if (p->parent == parent_pid) {
            return 1;
        }
    }
    return 0;
}

int process_mt_init(void) {
    int rc = thread_init();
    if (rc != OA_THREAD_OK) {
        return rc;
    }
    context_set_aspace_switch((oa_context_aspace_switch_t)aspace_switch);
    g_head = 0;
    g_free_processes = 0;
    g_count = 0;
    memset(g_waiters, 0, sizeof(g_waiters));
    g_cleanup_hook = 0;
    memset(g_cleanup_hooks, 0, sizeof(g_cleanup_hooks));
    memset(g_lifecycle_hooks, 0, sizeof(g_lifecycle_hooks));
    return 0;
}

process_mt_pid_t process_mt_create(process_mt_entry_t entry,
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size) {
    if (!entry || !user_stack_top || !kernel_stack ||
        kernel_stack_size < 4096UL) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_t *p = alloc_process();
    if (!p) {
        return OA_PROCESS_MT_ENOMEM;
    }
    process_mt_pid_t pid = alloc_pid();
    if (pid <= 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    process_mt_pid_t parent = process_mt_current();
    if (notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_CREATE, pid, parent,
                         0, 0, 0) != 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    oa_tid_t tid = thread_create(
        pid, entry, arg, user_stack_top, kernel_stack, kernel_stack_size,
        (void *)0, OA_THREAD_FLAG_KERNEL | OA_THREAD_FLAG_FPU);
    if (tid <= 0) {
        (void)notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_REMOVE, pid,
                               parent, 0, 0, 0);
        free_process(p);
        return (process_mt_pid_t)tid;
    }
    p->pid = pid;
    p->main_tid = tid;
    p->parent = parent;
    p->pgid = pid;
    p->sid = pid;
    p->level = OA_PROCESS_MT_LEVEL_KERNEL;
    p->state = OA_PROCESS_MT_STATE_RUNNABLE;
    p->affinity = -1;
    p->start_ticks = timer_ticks();
    p->aspace = 0;
    link_process(p);
    return pid;
}

process_mt_pid_t process_mt_create_user(process_mt_entry_t entry,
                             void *arg,
                             void *user_stack_top,
                             void *aspace) {
    if (!entry || !user_stack_top || !aspace) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_t *p = alloc_process();
    if (!p) {
        return OA_PROCESS_MT_ENOMEM;
    }
    process_mt_pid_t pid = alloc_pid();
    if (pid <= 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    process_mt_pid_t parent = process_mt_current();
    if (notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_CREATE, pid, parent,
                         0, 0, 0) != 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    oa_tid_t tid = thread_create_user(
        pid, entry, arg, user_stack_top, aspace,
        OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU | OA_THREAD_FLAG_ASPACE);
    if (tid <= 0) {
        (void)notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_REMOVE, pid,
                               parent, 0, 0, 0);
        free_process(p);
        return (process_mt_pid_t)tid;
    }
    p->pid = pid;
    p->main_tid = tid;
    p->parent = parent;
    p->pgid = pid;
    p->sid = pid;
    p->level = OA_PROCESS_MT_LEVEL_USER;
    p->state = OA_PROCESS_MT_STATE_RUNNABLE;
    p->affinity = -1;
    p->start_ticks = timer_ticks();
    p->aspace = aspace;
    link_process(p);
    return pid;
}

int process_mt_set_user_args(process_mt_pid_t pid,
                          unsigned long argc,
                          unsigned long argv,
                          unsigned long envp) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    oa_context_t ctx = thread_context(p->main_tid);
    if (!ctx) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (context_set_reg(ctx, OA_CONTEXT_REG_ARG0, argc) != OA_CONTEXT_OK ||
        context_set_reg(ctx, OA_CONTEXT_REG_ARG1, argv) != OA_CONTEXT_OK ||
        context_set_reg(ctx, OA_CONTEXT_REG_ARG2, envp) != OA_CONTEXT_OK) {
        return OA_PROCESS_MT_EINVAL;
    }
    return 0;
}

process_mt_pid_t process_mt_fork(process_mt_pid_t parent, void *aspace) {
    process_mt_t *parent_process = find_process(parent);
    if (!parent_process || !aspace) {
        return OA_PROCESS_MT_EINVAL;
    }
    oa_tid_t parent_tid = active_tid(parent_process);
    oa_thread_info_t parent_info;
    if (parent_tid <= 0 ||
        thread_info(parent_tid, &parent_info) != OA_THREAD_OK) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_t *p = alloc_process();
    if (!p) {
        return OA_PROCESS_MT_ENOMEM;
    }
    process_mt_pid_t pid = alloc_pid();
    if (pid <= 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    if (notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_FORK, pid, parent,
                         0, parent_tid, 0) != 0) {
        free_process(p);
        return OA_PROCESS_MT_ENOMEM;
    }
    unsigned int flags =
        (parent_info.flags &
         (OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU | OA_THREAD_FLAG_ASPACE |
          OA_THREAD_FLAG_KERNEL)) |
        OA_THREAD_FLAG_ASPACE;
    oa_tid_t tid = thread_clone_user(parent_tid, pid, aspace, flags);
    if (tid <= 0) {
        (void)notify_lifecycle(OA_PROCESS_MT_EVENT_PROCESS_REMOVE, pid,
                               parent, 0, 0, 0);
        free_process(p);
        return (process_mt_pid_t)tid;
    }
    p->pid = pid;
    p->main_tid = tid;
    p->parent = parent;
    p->pgid = parent_process->pgid;
    p->sid = parent_process->sid;
    p->level = parent_process->level;
    p->state = OA_PROCESS_MT_STATE_RUNNABLE;
    p->affinity = parent_process->affinity;
    p->uid = parent_process->uid;
    p->nocldwait = parent_process->nocldwait;
    p->start_ticks = timer_ticks();
    p->aspace = aspace;
    (void)notify_lifecycle(OA_PROCESS_MT_EVENT_THREAD_COPY, pid, parent,
                           tid, parent_tid, 0);
    strncpy(p->name, parent_process->name, OA_PROCESS_MT_NAME_MAX - 1);
    p->name[OA_PROCESS_MT_NAME_MAX - 1] = 0;
    if (p->name[0]) {
        (void)thread_set_name(tid, p->name);
    }
    link_process(p);
    return pid;
}

void *process_mt_frame(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    return thread_frame(active_tid(p));
}

int process_mt_set_frame(process_mt_pid_t pid, void *frame) {
    process_mt_t *p = find_process(pid);
    if (!p || !frame) {
        return OA_PROCESS_MT_EINVAL;
    }
    return thread_set_frame(active_tid(p), frame) == OA_THREAD_OK
               ? 0
               : OA_PROCESS_MT_EINVAL;
}

struct oa_context *process_mt_context(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    return thread_context(active_tid(p));
}

void *process_mt_switch_to(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    oa_tid_t tid = select_thread_for_process(p);
    return tid > 0 ? thread_switch_to(tid) : 0;
}

int process_mt_set_result(process_mt_pid_t pid, unsigned long value) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    return thread_set_result(active_tid(p), value) == OA_THREAD_OK
               ? 0
               : OA_PROCESS_MT_EINVAL;
}

int process_mt_set_aspace(process_mt_pid_t pid, void *space) {
    process_mt_t *p = find_process(pid);
    if (!p || !space) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->aspace = space;
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK ||
            info.tgid != pid) {
            continue;
        }
        oa_context_t ctx = thread_context(tid);
        if (ctx && context_bind_aspace(ctx, space) != OA_CONTEXT_OK) {
            return OA_PROCESS_MT_EINVAL;
        }
    }
    return 0;
}

void *process_mt_aspace(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p ? p->aspace : 0;
}

process_mt_pid_t process_mt_current(void) {
    oa_tid_t tid = thread_current();
    if (tid <= 0) {
        return 0;
    }
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    process_mt_t *p = find_process(info.tgid);
    return p ? p->pid : 0;
}

void process_mt_account_tick(void) {
    process_mt_t *p = find_process(process_mt_current());
    if (p && sync_process_state(p) == OA_PROCESS_MT_STATE_RUNNABLE) {
        p->cpu_ticks++;
    }
}

int process_mt_set_current(process_mt_pid_t pid) {
    if (pid == 0) {
        return thread_set_current(0) == OA_THREAD_OK ? 0 : OA_PROCESS_MT_EINVAL;
    }
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    oa_tid_t tid = select_thread_for_process(p);
    if (tid <= 0) {
        return OA_PROCESS_MT_EINVAL;
    }
    return thread_set_current(tid) == OA_THREAD_OK ? 0 : OA_PROCESS_MT_EINVAL;
}

int process_mt_count(void) {
    return g_count;
}

int process_mt_exit(process_mt_pid_t pid, int code) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_pid_t parent = p->parent;
    for (process_mt_t *q = g_head; q; q = q->next) {
        if (q != p && q->parent == pid) {
            q->parent = 0;
        }
    }
    p->state = OA_PROCESS_MT_STATE_DEAD;
    p->exit_code = code;
    process_mt_t *parent_proc = parent > 0 ? find_process(parent) : 0;
    int nocldwait = parent_proc && parent_proc->nocldwait;
    process_mt_event_t exit_ev;
    memset(&exit_ev, 0, sizeof(exit_ev));
    exit_ev.type = OA_PROCESS_MT_EVENT_PROCESS_EXIT;
    exit_ev.pid = pid;
    exit_ev.parent = parent;
    exit_ev.code = code;
    exit_ev.nocldwait = nocldwait;
    (void)dispatch_lifecycle(&exit_ev);
    p->exec_restore_pending = 0;
    notify_cleanup(p);
    (void)thread_exit_group(pid, code);
    wake_process_thread_waiters(pid);
    if (parent_proc && parent_proc->nocldwait) {
        p->parent = 0;
        return 0;
    }
    wake_process_waiters(pid, parent);
    if (wake_parent(pid, code)) {
        (void)try_reap_process(p);
    }
    return 0;
}

process_mt_pid_t process_mt_next_runnable(process_mt_pid_t current) {
    if (!g_head) {
        return 0;
    }
    process_mt_t *cur = find_process(current);
    process_mt_t *start = cur && cur->next ? cur->next : g_head;
    process_mt_t *p = start;
    do {
        if (process_mt_is_available(p->pid)) {
            return p->pid;
        }
        p = p->next ? p->next : g_head;
    } while (p != start);
    return 0;
}

int process_mt_exit_code(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (sync_process_state(p) != OA_PROCESS_MT_STATE_DEAD) {
        return OA_PROCESS_MT_EINVAL;
    }
    return p->exit_code;
}

int process_mt_is_runnable(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    return sync_process_state(p) == OA_PROCESS_MT_STATE_RUNNABLE;
}

int process_mt_is_available(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p || p->kill_pending) {
        return 0;
    }
    if (sync_process_state(p) != OA_PROCESS_MT_STATE_RUNNABLE) {
        return 0;
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == pid && info.state == OA_THREAD_STATE_RUNNABLE &&
            thread_is_available(tid)) {
            return 1;
        }
    }
    return 0;
}

int process_mt_affinity(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p ? p->affinity : OA_PROCESS_MT_EINVAL;
}

int process_mt_set_uid(process_mt_pid_t pid, unsigned int uid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->uid = uid;
    return 0;
}

unsigned int process_mt_uid(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p ? p->uid : 0;
}

int process_mt_set_sched_priority(int target, int priority) {
    if (target <= 0) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_pid_t cur_pid = process_mt_current();
    oa_tid_t cur_tid = thread_current();
    if (target == (int)cur_tid) {
        return thread_set_priority(cur_tid, priority) == OA_THREAD_OK ? 0
                                                                       : -22;
    }
    process_mt_t *p = find_process(target);
    if (p) {
        int updated = 0;
        for (oa_tid_t tid = thread_first(); tid > 0;
             tid = thread_next(tid)) {
            oa_thread_info_t info;
            if (thread_info(tid, &info) == OA_THREAD_OK &&
                info.tgid == p->pid) {
                (void)thread_set_priority(tid, priority);
                updated++;
            }
        }
        return updated > 0 ? 0 : -22;
    }
    if (target == (int)cur_pid) {
        for (oa_tid_t tid = thread_first(); tid > 0;
             tid = thread_next(tid)) {
            oa_thread_info_t info;
            if (thread_info(tid, &info) == OA_THREAD_OK &&
                info.tgid == cur_pid) {
                (void)thread_set_priority(tid, priority);
            }
        }
        return 0;
    }
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)target, &info) == OA_THREAD_OK) {
        return thread_set_priority((oa_tid_t)target, priority) ==
                       OA_THREAD_OK
                   ? 0
                   : -22;
    }
    return OA_PROCESS_MT_ESRCH;
}

int process_mt_mark_kill(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->kill_pending = 1;
    return 0;
}

int process_mt_kill_pending(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p ? p->kill_pending : 0;
}

int process_mt_getpgid(process_mt_pid_t pid) {
    if (pid == 0) {
        pid = process_mt_current();
    }
    process_mt_t *p = find_process(pid);
    return p ? p->pgid : OA_PROCESS_MT_ESRCH;
}

int process_mt_setpgid(process_mt_pid_t pid, process_mt_pid_t pgid) {
    int caller = process_mt_current();
    if (pid == 0) {
        pid = caller;
    }
    if (pid <= 0 || pgid < 0) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_ESRCH;
    }
    if (caller > 0 && pid != caller && p->parent != caller) {
        return OA_PROCESS_MT_EPERM;
    }
    process_mt_t *c = caller > 0 ? find_process(caller) : 0;
    if (p->sid == p->pid) {
        return OA_PROCESS_MT_EPERM;
    }
    if (c && p->sid != c->sid) {
        return OA_PROCESS_MT_EPERM;
    }
    if (pgid == 0) {
        pgid = pid;
    }
    if (pgid != pid) {
        int found = 0;
        for (process_mt_t *q = g_head; q; q = q->next) {
            if (q->pgid == pgid && q->sid == p->sid) {
                found = 1;
                break;
            }
        }
        if (!found) {
            return OA_PROCESS_MT_EPERM;
        }
    }
    p->pgid = pgid;
    return 0;
}

int process_mt_setsid(process_mt_pid_t pid) {
    if (pid == 0) {
        pid = process_mt_current();
    }
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_ESRCH;
    }
    if (p->pgid == p->pid) {
        return OA_PROCESS_MT_EPERM;
    }
    p->sid = p->pid;
    p->pgid = p->pid;
    return p->pid;
}

int process_mt_getsid(process_mt_pid_t pid) {
    if (pid == 0) {
        pid = process_mt_current();
    }
    process_mt_t *p = find_process(pid);
    return p ? p->sid : OA_PROCESS_MT_ESRCH;
}

int process_mt_mark_exec(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->exec_restore_pending = 1;
    return 0;
}

int process_mt_take_exec(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    int pending = p->exec_restore_pending;
    p->exec_restore_pending = 0;
    return pending;
}

int process_mt_running_cpu(process_mt_pid_t pid) {
    return current_tid_of_process(pid) > 0 ? (int)cpu_id() : -1;
}

int process_mt_set_affinity(process_mt_pid_t pid, int cpu) {
    process_mt_t *p = find_process(pid);
    if (!p || cpu < -1 || cpu >= OA_PROCESS_MT_CPUS) {
        return OA_PROCESS_MT_EINVAL;
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK && info.tgid == pid) {
            if (thread_set_affinity(tid, cpu) != OA_THREAD_OK) {
                return OA_PROCESS_MT_EINVAL;
            }
        }
    }
    p->affinity = cpu;
    return 0;
}

int process_mt_is_blocked(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    return sync_process_state(p) == OA_PROCESS_MT_STATE_BLOCKED;
}

int process_mt_is_stopped(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    return sync_process_state(p) == OA_PROCESS_MT_STATE_STOPPED;
}

static void notify_parent_status(process_mt_t *p, int code) {
    if (!p || p->parent <= 0) {
        return;
    }
    process_mt_t *parent = find_process(p->parent);
    if (parent && parent->state != OA_PROCESS_MT_STATE_DEAD) {
        (void)notify_lifecycle(OA_PROCESS_MT_EVENT_PARENT_STATUS, p->pid,
                               p->parent, 0, 0, code);
    }
}

int process_mt_stop_with_signal(process_mt_pid_t pid, int sig) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    int state = sync_process_state(p);
    if (state == OA_PROCESS_MT_STATE_DEAD) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (state == OA_PROCESS_MT_STATE_STOPPED) {
        return 0;
    }
    p->state = OA_PROCESS_MT_STATE_STOPPED;
    p->stop_signal = sig > 0 ? sig : 19;
    p->stop_reported = 0;
    p->continued_event = 0;
    p->waiting_for = 0;
    for (oa_tid_t tid = thread_first(); tid > 0;
         tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK &&
            info.tgid == pid) {
            (void)thread_stop(tid);
        }
    }
    notify_parent_status(p, 5);
    return 0;
}

int process_mt_stop(process_mt_pid_t pid) {
    return process_mt_stop_with_signal(pid, 19);
}

int process_mt_continue(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (sync_process_state(p) == OA_PROCESS_MT_STATE_STOPPED) {
        p->state = OA_PROCESS_MT_STATE_RUNNABLE;
        p->stop_reported = 0;
        p->continued_event = 1;
        for (oa_tid_t tid = thread_first(); tid > 0;
             tid = thread_next(tid)) {
            oa_thread_info_t info;
            if (thread_info(tid, &info) == OA_THREAD_OK &&
                info.tgid == pid) {
                (void)thread_continue(tid);
            }
        }
        notify_parent_status(p, 6);
    }
    return 0;
}

int process_mt_set_nocldwait(process_mt_pid_t pid, int on) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->nocldwait = on != 0;
    return 0;
}

process_mt_pid_t process_mt_wait(process_mt_pid_t pid, int *code) {
    if (pid > 0) {
        process_mt_t *p = find_process(pid);
        if (!p || sync_process_state(p) != OA_PROCESS_MT_STATE_DEAD) {
            return 0;
        }
        int value = p->exit_code;
        if (try_reap_process(p) != 0) {
            return 0;
        }
        if (code) {
            *code = value;
        }
        return pid;
    }
    process_mt_t *p = g_head;
    while (p) {
        process_mt_t *next = p->next;
        if (sync_process_state(p) == OA_PROCESS_MT_STATE_DEAD) {
            process_mt_pid_t found = p->pid;
            int value = p->exit_code;
            if (try_reap_process(p) == 0) {
                if (code) {
                    *code = value;
                }
                return found;
            }
        }
        p = next;
    }
    return 0;
}

int process_mt_set_parent(process_mt_pid_t pid, process_mt_pid_t parent) {
    process_mt_t *p = find_process(pid);
    if (!p || (parent != 0 && !find_process(parent))) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->parent = parent;
    return 0;
}

static int process_mt_wait_event(process_mt_t *p, int *code, int options) {
    int state = sync_process_state(p);
    if (state == OA_PROCESS_MT_STATE_DEAD) {
        int value = p->exit_code;
        if (try_reap_process(p) != 0) {
            return 0;
        }
        if (code) {
            *code = value;
        }
        return 1;
    }
    if (state == OA_PROCESS_MT_STATE_STOPPED && !p->stop_reported &&
        (options & 2)) {
        p->stop_reported = 1;
        if (code) {
            *code = 0x40000000 | (p->stop_signal & 0xff);
        }
        return 1;
    }
    if (p->continued_event && (options & 8)) {
        p->continued_event = 0;
        if (code) {
            *code = 0x20000000 | 18;
        }
        return 1;
    }
    return 0;
}

int process_mt_try_wait_opts(process_mt_pid_t pid, int *code, int options) {
    process_mt_pid_t current = process_mt_current();
    if (pid > 0) {
        process_mt_t *p = find_process(pid);
        if (!p || p->parent != current) {
            return OA_PROCESS_MT_ECHILD;
        }
        if (process_mt_wait_event(p, code, options)) {
            return pid;
        }
        return OA_PROCESS_MT_EAGAIN;
    }

    int any_child = 0;
    for (process_mt_t *p = g_head; p;) {
        process_mt_t *next = p->next;
        if (p->parent == current) {
            any_child = 1;
            process_mt_pid_t found = p->pid;
            if (process_mt_wait_event(p, code, options)) {
                return found;
            }
        }
        p = next;
    }
    return any_child ? OA_PROCESS_MT_EAGAIN : OA_PROCESS_MT_ECHILD;
}

int process_mt_try_wait(process_mt_pid_t pid, int *code) {
    return process_mt_try_wait_opts(pid, code, 0);
}

int process_mt_block(process_mt_pid_t pid, process_mt_pid_t waiting_for) {
    process_mt_t *p = find_process(pid);
    if (!p || sync_process_state(p) != OA_PROCESS_MT_STATE_RUNNABLE) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->state = OA_PROCESS_MT_STATE_BLOCKED;
    p->waiting_for = waiting_for;
    p->wake_tick = 0;
    block_threads_of(pid);
    return 0;
}

int process_mt_wake(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    if (!p || p->state != OA_PROCESS_MT_STATE_BLOCKED) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->state = OA_PROCESS_MT_STATE_RUNNABLE;
    p->waiting_for = 0;
    p->wait_mask = 0;
    p->wake_tick = 0;
    wake_threads_of(pid);
    return 0;
}

int process_mt_sleep_ticks(process_mt_pid_t pid, unsigned long long ticks) {
    process_mt_t *p = find_process(pid);
    if (!p || sync_process_state(p) != OA_PROCESS_MT_STATE_RUNNABLE ||
        ticks == 0) {
        return OA_PROCESS_MT_EINVAL;
    }
    unsigned long long now = timer_ticks();
    p->state = OA_PROCESS_MT_STATE_BLOCKED;
    p->waiting_for = 0;
    p->wait_mask = 0;
    p->wake_tick = now + ticks;
    if (p->wake_tick == 0) {
        p->wake_tick = 1;
    }
    block_threads_of(pid);
    return 0;
}

int process_mt_wake_expired(unsigned long long now_ticks) {
    int woke = 0;
    for (process_mt_t *p = g_head; p; p = p->next) {
        if (p->state == OA_PROCESS_MT_STATE_BLOCKED &&
            p->wake_tick != 0 && now_ticks >= p->wake_tick) {
            if (process_mt_wake(p->pid) == 0) {
                woke++;
            }
        }
    }
    return woke;
}

int process_mt_reap_orphans(void) {
    int count = 0;
    process_mt_t *p = g_head;
    while (p) {
        process_mt_t *next = p->next;
        if (p->parent == 0 &&
            sync_process_state(p) == OA_PROCESS_MT_STATE_DEAD) {
            if (try_reap_process(p) == 0) {
                count++;
            }
        }
        p = next;
    }
    return count;
}

process_mt_tid_t process_mt_thread_current(void) {
    return (process_mt_tid_t)thread_current();
}

static unsigned int thread_flags_for_process(process_mt_t *p,
                                              unsigned int flags) {
    if (flags & ~OA_PROCESS_MT_THREAD_FLAG_DETACHED) {
        return 0;
    }
    oa_thread_info_t main_info;
    unsigned int base = OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU;
    if (p->main_tid > 0 &&
        thread_info(p->main_tid, &main_info) == OA_THREAD_OK) {
        base = main_info.flags &
               (OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU |
                OA_THREAD_FLAG_ASPACE | OA_THREAD_FLAG_KERNEL);
    }
    if (p->aspace) {
        base |= OA_THREAD_FLAG_ASPACE;
    }
    if (flags & OA_PROCESS_MT_THREAD_FLAG_DETACHED) {
        base |= OA_THREAD_FLAG_DETACHED;
    }
    return base;
}

process_mt_tid_t process_mt_thread_create(process_mt_pid_t pid,
                                          process_mt_entry_t entry,
                                          void *arg,
                                          void *user_stack_top,
                                          void *kernel_stack,
                                          unsigned long kernel_stack_size,
                                          unsigned int flags) {
    process_mt_t *p = find_process(pid);
    if (!p || !entry || !user_stack_top || !kernel_stack ||
        kernel_stack_size < 4096UL) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (flags & ~OA_PROCESS_MT_THREAD_FLAG_DETACHED) {
        return OA_PROCESS_MT_EINVAL;
    }
    unsigned int tflags = thread_flags_for_process(p, flags);
    oa_tid_t tid = thread_create(p->pid, entry, arg, user_stack_top,
                                 kernel_stack, kernel_stack_size, p->aspace,
                                 tflags);
    return (process_mt_tid_t)tid;
}

process_mt_tid_t process_mt_thread_create_user(process_mt_pid_t pid,
                                               process_mt_entry_t entry,
                                               void *arg,
                                               void *user_stack_top,
                                               unsigned int flags) {
    process_mt_t *p = find_process(pid);
    if (!p || !entry || !user_stack_top) {
        return OA_PROCESS_MT_EINVAL;
    }
    if (flags & ~OA_PROCESS_MT_THREAD_FLAG_DETACHED) {
        return OA_PROCESS_MT_EINVAL;
    }
    unsigned int tflags = thread_flags_for_process(p, flags);
    oa_tid_t tid = thread_create_user(p->pid, entry, arg, user_stack_top,
                                      p->aspace, tflags);
    return (process_mt_tid_t)tid;
}

int process_mt_thread_exit(process_mt_tid_t tid_arg, int code) {
    oa_tid_t tid = (oa_tid_t)tid_arg;
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
        return OA_PROCESS_MT_EINVAL;
    }
    process_mt_pid_t pid = info.tgid;
    int rc = thread_exit(tid, code);
    if (rc != OA_THREAD_OK) {
        return OA_PROCESS_MT_EINVAL;
    }
    (void)notify_lifecycle(OA_PROCESS_MT_EVENT_THREAD_EXIT, pid, 0, tid,
                           0, code);
    wake_thread_waiters(tid);
    process_mt_t *p = find_process(pid);
    if (p) {
        int live = 0;
        scan_threads(pid, &live, 0, 0);
        if (live == 0) {
            notify_cleanup(p);
            wake_process_waiters(pid, p->parent);
        }
    }
    return 0;
}

int process_mt_thread_join(process_mt_tid_t tid_arg, int *code) {
    oa_tid_t tid = (oa_tid_t)tid_arg;
    oa_tid_t cur = thread_current();
    for (;;) {
        cpu_irq_disable();
        int rc = thread_join(tid, code);
        if (rc == OA_THREAD_OK) {
            cpu_irq_enable();
            return 0;
        }
        if (rc != OA_THREAD_EAGAIN) {
            cpu_irq_enable();
            return rc == OA_THREAD_EINVAL ? OA_PROCESS_MT_EINVAL : rc;
        }
        if (cur <= 0) {
            cpu_irq_enable();
            return OA_PROCESS_MT_EAGAIN;
        }
        if (cur == tid) {
            cpu_irq_enable();
            return OA_PROCESS_MT_EINVAL;
        }
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK) {
            cpu_irq_enable();
            return OA_PROCESS_MT_EINVAL;
        }
        clear_waiter(cur);
        if (register_waiter(OA_PROCESS_MT_WAITER_THREAD, cur, tid, 0, 0) !=
            0) {
            cpu_irq_enable();
            return OA_PROCESS_MT_EAGAIN;
        }
        if (thread_block(cur) != OA_THREAD_OK) {
            clear_waiter(cur);
            cpu_irq_enable();
            return OA_PROCESS_MT_EINVAL;
        }
        cpu_irq_enable();
        cpu_wfi();
        clear_waiter(cur);
    }
}

int process_mt_thread_detach(process_mt_tid_t tid_arg) {
    oa_tid_t tid = (oa_tid_t)tid_arg;
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
        return OA_PROCESS_MT_EINVAL;
    }
    return thread_detach(tid) == OA_THREAD_OK ? 0 : OA_PROCESS_MT_EINVAL;
}

int process_mt_thread_set_tls(process_mt_tid_t tid_arg, unsigned long tls) {
    oa_tid_t tid = (oa_tid_t)tid_arg;
    return thread_set_tls(tid, tls) == OA_THREAD_OK
               ? 0
               : OA_PROCESS_MT_EINVAL;
}

unsigned long process_mt_thread_tls(process_mt_tid_t tid_arg) {
    oa_tid_t tid = (oa_tid_t)tid_arg;
    return thread_tls(tid);
}

process_mt_pid_t process_mt_wait_block(process_mt_pid_t pid, int *code) {
    oa_tid_t cur = thread_current();
    process_mt_pid_t waiter_pid = process_mt_current();
    for (;;) {
        cpu_irq_disable();
        process_mt_pid_t found = process_mt_wait(pid, code);
        if (found != 0) {
            cpu_irq_enable();
            return found;
        }
        if (cur <= 0) {
            cpu_irq_enable();
            return 0;
        }
        if (pid > 0 && !find_process(pid)) {
            cpu_irq_enable();
            return OA_PROCESS_MT_EINVAL;
        }
        if (pid == 0 && !has_child_process(waiter_pid)) {
            cpu_irq_enable();
            return 0;
        }
        clear_waiter(cur);
        if (register_waiter(OA_PROCESS_MT_WAITER_PROCESS, cur, 0, pid,
                            waiter_pid) != 0) {
            cpu_irq_enable();
            return 0;
        }
        if (thread_block(cur) != OA_THREAD_OK) {
            clear_waiter(cur);
            cpu_irq_enable();
            return 0;
        }
        cpu_irq_enable();
        cpu_wfi();
        clear_waiter(cur);
    }
}

int process_mt_info(process_mt_pid_t pid, process_mt_info_t *info) {
    process_mt_t *p = find_process(pid);
    if (!p || !info) {
        return OA_PROCESS_MT_EINVAL;
    }
    int state = sync_process_state(p);
    oa_thread_info_t tinfo;
    oa_tid_t tid = active_tid(p);
    int cpu = -1;
    if (tid > 0 && thread_info(tid, &tinfo) == OA_THREAD_OK) {
        cpu = tinfo.cpu;
    }
    memset(info, 0, sizeof(*info));
    info->pid = p->pid;
    info->parent = p->parent;
    info->level = p->level;
    info->state = state;
    info->cpu = cpu;
    info->exit_code = p->exit_code;
    info->mem_bytes = p->aspace
                          ? aspace_memory_bytes((oa_aspace_t)p->aspace)
                          : 0;
    info->cpu_ticks = p->cpu_ticks;
    info->start_ticks = p->start_ticks;
    strncpy(info->name, p->name, OA_PROCESS_MT_NAME_MAX - 1);
    info->name[OA_PROCESS_MT_NAME_MAX - 1] = 0;
    return 0;
}

int process_mt_set_name(process_mt_pid_t pid, const char *name) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    strncpy(p->name, name ? name : "", OA_PROCESS_MT_NAME_MAX - 1);
    p->name[OA_PROCESS_MT_NAME_MAX - 1] = 0;
    if (p->main_tid > 0) {
        (void)thread_set_name(p->main_tid, p->name);
    }
    return 0;
}

const char *process_mt_name(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p ? p->name : "";
}

process_mt_pid_t process_mt_first(void) {
    return g_head ? g_head->pid : 0;
}

process_mt_pid_t process_mt_next(process_mt_pid_t pid) {
    process_mt_t *p = find_process(pid);
    return p && p->next ? p->next->pid : 0;
}

int process_mt_set_wait_mask(process_mt_pid_t pid, unsigned long mask) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->wait_mask = mask;
    return 0;
}

unsigned long process_mt_take_events(process_mt_pid_t pid, unsigned long mask) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return 0;
    }
    unsigned long ready = p->events & mask;
    p->events &= ~mask;
    return ready;
}

int process_mt_raise_event(process_mt_pid_t pid, unsigned long bits) {
    process_mt_t *p = find_process(pid);
    if (!p) {
        return OA_PROCESS_MT_EINVAL;
    }
    p->events |= bits;
    if (p->state == OA_PROCESS_MT_STATE_BLOCKED && p->wait_mask != 0 &&
        (p->events & p->wait_mask) != 0) {
        unsigned long ready = p->events & p->wait_mask;
        p->events &= ~ready;
        p->wait_mask = 0;
        p->state = OA_PROCESS_MT_STATE_RUNNABLE;
        p->waiting_for = 0;
        wake_threads_of(pid);
        oa_tid_t tid = active_tid(p);
        if (tid > 0) {
            (void)thread_set_result(tid, ready);
        }
    }
    return 0;
}
