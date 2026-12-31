/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Dynamic kernel thread table.  A thread owns a context.v1 execution context
 * and shares the address space of its thread group (tgid).  Descriptors and
 * kernel stacks come from PMM pages and are recycled through free lists.
 */

#include "thread.h"
#include "context.h"
#include "cpu.h"
#include "pmm.h"
#include "string.h"

#define OA_PAGE_SIZE 4096UL
#define OA_KERNEL_STACK_PAGES 2UL
#define OA_KERNEL_STACK_SIZE (OA_PAGE_SIZE * OA_KERNEL_STACK_PAGES)
#define OA_THREAD_CPUS 8
#define OA_THREAD_PENDING_CONTEXTS 64
#define OA_THREAD_FLAG_MASK \
    (OA_THREAD_FLAG_DETACHED | OA_THREAD_FLAG_USER | \
     OA_THREAD_FLAG_FPU | OA_THREAD_FLAG_ASPACE | OA_THREAD_FLAG_KERNEL)

typedef struct oa_thread {
    oa_tid_t tid;
    int tgid;
    int state;
    int exit_code;
    unsigned int flags;
    int detached;
    int affinity;
    int priority;
    int stopped;
    int cpu;
    int last_cpu;
    unsigned long tls;
    oa_context_t context;
    void *aspace;
    void *kernel_stack;
    unsigned long kernel_stack_size;
    int owns_stack;
    char name[OA_THREAD_NAME_MAX];
    struct oa_thread *next;
} oa_thread_t;

static oa_thread_t *g_head;
static oa_thread_t *g_free_threads;
static void *g_free_stacks;
static oa_thread_t *g_current[OA_THREAD_CPUS];
static oa_context_t g_pending_contexts[OA_THREAD_PENDING_CONTEXTS];
static int g_pending_context_count;
static int g_count;

static unsigned int current_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_THREAD_CPUS ? id : 0;
}

static void defer_context_destroy(oa_context_t ctx) {
    if (!ctx) {
        return;
    }
    if (context_destroy(ctx) == OA_CONTEXT_EBUSY &&
        g_pending_context_count < OA_THREAD_PENDING_CONTEXTS) {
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

static oa_thread_t *find_thread(oa_tid_t tid) {
    for (oa_thread_t *t = g_head; t; t = t->next) {
        if (t->tid == tid) {
            return t;
        }
    }
    return 0;
}

static int is_current_thread(const oa_thread_t *thread) {
    for (unsigned int i = 0; i < OA_THREAD_CPUS; i++) {
        if (g_current[i] == thread) {
            return 1;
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

static oa_thread_t *alloc_thread(void) {
    oa_thread_t *t = g_free_threads;
    if (t) {
        g_free_threads = t->next;
        memset(t, 0, sizeof(*t));
        return t;
    }
    return alloc_page();
}

static void free_thread(oa_thread_t *t) {
    if (!t) {
        return;
    }
    if (t->owns_stack) {
        free_stack(t->kernel_stack);
    }
    t->kernel_stack = 0;
    t->next = g_free_threads;
    g_free_threads = t;
}

static void link_thread(oa_thread_t *t) {
    t->next = g_head;
    g_head = t;
    g_count++;
}

static void reap_thread(oa_thread_t *t) {
    oa_thread_t **link = &g_head;
    while (*link && *link != t) {
        link = &(*link)->next;
    }
    if (*link != t) {
        return;
    }
    *link = t->next;
    g_count--;
    for (unsigned int i = 0; i < OA_THREAD_CPUS; i++) {
        if (g_current[i] == t) {
            g_current[i] = 0;
        }
    }
    if (t->context) {
        defer_context_destroy(t->context);
        t->context = 0;
    }
    free_thread(t);
}

static oa_tid_t alloc_tid(void) {
    for (oa_tid_t tid = 1; tid > 0; tid++) {
        if (!find_thread(tid)) {
            return tid;
        }
    }
    return 0;
}

static unsigned int context_flags_for_thread(unsigned int flags,
                                             void *aspace) {
    unsigned int ctx_flags = 0;
    if (flags & OA_THREAD_FLAG_USER) {
        ctx_flags |= OA_CONTEXT_FLAG_USER;
    }
    if (flags & OA_THREAD_FLAG_FPU) {
        ctx_flags |= OA_CONTEXT_FLAG_FPU;
    }
    if ((flags & OA_THREAD_FLAG_ASPACE) && aspace) {
        ctx_flags |= OA_CONTEXT_FLAG_ASPACE;
    }
    if (flags & OA_THREAD_FLAG_KERNEL) {
        ctx_flags |= OA_CONTEXT_FLAG_KERNEL;
    }
    return ctx_flags;
}

int thread_init(void) {
    int rc = context_init();
    if (rc != OA_CONTEXT_OK && rc != OA_CONTEXT_EBUSY) {
        return (int)rc;
    }
    g_head = 0;
    g_free_threads = 0;
    g_free_stacks = 0;
    for (unsigned int i = 0; i < OA_THREAD_CPUS; i++) {
        g_current[i] = 0;
    }
    g_pending_context_count = 0;
    g_count = 0;
    return OA_THREAD_OK;
}

int thread_count(void) {
    return g_count;
}

static oa_tid_t thread_create_impl(int tgid,
                                   thread_entry_t entry,
                                   void *arg,
                                   void *user_stack_top,
                                   void *kernel_stack,
                                   unsigned long kernel_stack_size,
                                   void *aspace,
                                   unsigned int flags,
                                   int owns_stack) {
    if (!entry || !user_stack_top || !kernel_stack ||
        kernel_stack_size < 4096UL || tgid < 0) {
        return OA_THREAD_EINVAL;
    }
    if ((flags & ~OA_THREAD_FLAG_MASK) != 0) {
        return OA_THREAD_ENOTSUP;
    }
    oa_thread_t *t = alloc_thread();
    if (!t) {
        return OA_THREAD_ENOMEM;
    }
    oa_context_t context = 0;
    unsigned int ctx_flags = context_flags_for_thread(flags, aspace);
    int rc = context_create_user(entry, arg, user_stack_top, kernel_stack,
                                 kernel_stack_size, aspace, ctx_flags,
                                 &context);
    if (rc != OA_CONTEXT_OK) {
        free_thread(t);
        return (oa_tid_t)rc;
    }
    oa_tid_t tid = alloc_tid();
    if (tid <= 0) {
        defer_context_destroy(context);
        free_thread(t);
        return OA_THREAD_ENOMEM;
    }
    t->tid = tid;
    t->tgid = tgid;
    t->state = OA_THREAD_STATE_RUNNABLE;
    t->flags = flags;
    t->detached = (flags & OA_THREAD_FLAG_DETACHED) ? 1 : 0;
    t->affinity = -1;
    t->priority = 0;
    t->cpu = -1;
    t->last_cpu = -1;
    t->tls = 0;
    t->context = context;
    t->aspace = aspace;
    t->kernel_stack = kernel_stack;
    t->kernel_stack_size = kernel_stack_size;
    t->owns_stack = owns_stack;
    t->name[0] = 0;
    link_thread(t);
    return t->tid;
}

oa_tid_t thread_create(int tgid,
                       thread_entry_t entry,
                       void *arg,
                       void *user_stack_top,
                       void *kernel_stack,
                       unsigned long kernel_stack_size,
                       void *aspace,
                       unsigned int flags) {
    return thread_create_impl(tgid, entry, arg, user_stack_top,
                              kernel_stack, kernel_stack_size, aspace, flags,
                              0);
}

oa_tid_t thread_create_user(int tgid,
                            thread_entry_t entry,
                            void *arg,
                            void *user_stack_top,
                            void *aspace,
                            unsigned int flags) {
    if (!entry || !user_stack_top || tgid < 0 ||
        (flags & ~OA_THREAD_FLAG_MASK) != 0) {
        return (flags & ~OA_THREAD_FLAG_MASK) != 0
                   ? OA_THREAD_ENOTSUP
                   : OA_THREAD_EINVAL;
    }
    void *stack = alloc_stack();
    if (!stack) {
        return OA_THREAD_ENOMEM;
    }
    oa_tid_t tid = thread_create_impl(tgid, entry, arg, user_stack_top,
                                      stack, OA_KERNEL_STACK_SIZE, aspace,
                                      flags, 1);
    if (tid <= 0) {
        free_stack(stack);
    }
    return tid;
}

static oa_tid_t thread_clone_impl(oa_tid_t parent_tid,
                                  int tgid,
                                  void *kernel_stack,
                                  unsigned long kernel_stack_size,
                                  void *aspace,
                                  unsigned int flags,
                                  int owns_stack) {
    if (tgid < 0 || !kernel_stack || kernel_stack_size < 4096UL) {
        return OA_THREAD_EINVAL;
    }
    if ((flags & ~OA_THREAD_FLAG_MASK) != 0) {
        return OA_THREAD_ENOTSUP;
    }
    oa_thread_t *parent = find_thread(parent_tid);
    if (!parent || !parent->context) {
        return OA_THREAD_EINVAL;
    }
    oa_thread_t *t = alloc_thread();
    if (!t) {
        return OA_THREAD_ENOMEM;
    }
    oa_context_t context = 0;
    int rc = context_clone(parent->context, kernel_stack, kernel_stack_size,
                           aspace, &context);
    if (rc != OA_CONTEXT_OK) {
        free_thread(t);
        return (oa_tid_t)rc;
    }
    oa_tid_t tid = alloc_tid();
    if (tid <= 0) {
        defer_context_destroy(context);
        free_thread(t);
        return OA_THREAD_ENOMEM;
    }
    void *effective_aspace = aspace ? aspace : parent->aspace;
    unsigned int effective_flags =
        parent->flags &
        (OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU | OA_THREAD_FLAG_ASPACE |
         OA_THREAD_FLAG_KERNEL);
    effective_flags |= flags & OA_THREAD_FLAG_DETACHED;
    if (effective_aspace) {
        effective_flags |= OA_THREAD_FLAG_ASPACE;
    }
    t->tid = tid;
    t->tgid = tgid;
    t->state = OA_THREAD_STATE_RUNNABLE;
    t->flags = effective_flags;
    t->detached = (flags & OA_THREAD_FLAG_DETACHED) ? 1 : 0;
    t->affinity = parent->affinity;
    t->priority = parent->priority;
    t->cpu = -1;
    t->last_cpu = -1;
    t->tls = parent->tls;
    t->context = context;
    t->aspace = effective_aspace;
    t->kernel_stack = kernel_stack;
    t->kernel_stack_size = kernel_stack_size;
    t->owns_stack = owns_stack;
    strncpy(t->name, parent->name, OA_THREAD_NAME_MAX - 1);
    t->name[OA_THREAD_NAME_MAX - 1] = 0;
    link_thread(t);
    return t->tid;
}

oa_tid_t thread_clone(oa_tid_t parent,
                      int tgid,
                      void *kernel_stack,
                      unsigned long kernel_stack_size,
                      void *aspace,
                      unsigned int flags) {
    return thread_clone_impl(parent, tgid, kernel_stack,
                             kernel_stack_size, aspace, flags, 0);
}

oa_tid_t thread_clone_user(oa_tid_t parent,
                           int tgid,
                           void *aspace,
                           unsigned int flags) {
    if (tgid < 0 || (flags & ~OA_THREAD_FLAG_MASK) != 0) {
        return (flags & ~OA_THREAD_FLAG_MASK) != 0
                   ? OA_THREAD_ENOTSUP
                   : OA_THREAD_EINVAL;
    }
    oa_thread_t *parent_thread = find_thread(parent);
    if (!parent_thread || !parent_thread->context) {
        return OA_THREAD_EINVAL;
    }
    void *stack = alloc_stack();
    if (!stack) {
        return OA_THREAD_ENOMEM;
    }
    oa_tid_t tid = thread_clone_impl(parent, tgid, stack,
                                     OA_KERNEL_STACK_SIZE, aspace, flags, 1);
    if (tid <= 0) {
        free_stack(stack);
    }
    return tid;
}

int thread_exit(oa_tid_t tid, int code) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    if (t->state == OA_THREAD_STATE_EXITED) {
        return OA_THREAD_OK;
    }
    t->state = OA_THREAD_STATE_EXITED;
    t->exit_code = code;
    if (t->detached && !is_current_thread(t)) {
        reap_thread(t);
    }
    return OA_THREAD_OK;
}

int thread_exit_group(int tgid, int code) {
    if (tgid <= 0) {
        return OA_THREAD_EINVAL;
    }
    int marked = 0;
    for (oa_thread_t *t = g_head; t; t = t->next) {
        if (t->tgid == tgid && t->state != OA_THREAD_STATE_EXITED) {
            t->state = OA_THREAD_STATE_EXITED;
            t->exit_code = code;
            marked++;
        }
    }
    (void)thread_reap();
    return marked;
}

int thread_detach(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    t->detached = 1;
    if (t->state == OA_THREAD_STATE_EXITED && !is_current_thread(t)) {
        reap_thread(t);
    }
    return OA_THREAD_OK;
}

int thread_join(oa_tid_t tid, int *code) {
    oa_thread_t *t = find_thread(tid);
    if (!t || t->detached || tid == thread_current()) {
        return OA_THREAD_EINVAL;
    }
    if (t->state != OA_THREAD_STATE_EXITED) {
        return OA_THREAD_EAGAIN;
    }
    if (code) {
        *code = t->exit_code;
    }
    reap_thread(t);
    return OA_THREAD_OK;
}

int thread_reap(void) {
    int count = 0;
    oa_thread_t *t = g_head;
    while (t) {
        oa_thread_t *next = t->next;
        if (t->state == OA_THREAD_STATE_EXITED && t->detached &&
            !is_current_thread(t)) {
            reap_thread(t);
            count++;
        }
        t = next;
    }
    return count;
}

oa_tid_t thread_current(void) {
    oa_thread_t *t = g_current[current_slot()];
    return t ? t->tid : 0;
}

oa_tid_t thread_self(void) {
    return thread_current();
}

int thread_set_current(oa_tid_t tid) {
    unsigned int slot = current_slot();
    oa_thread_t *old = g_current[slot];
    if (old && old->cpu == (int)slot) {
        old->cpu = -1;
    }
    if (tid == 0) {
        g_current[slot] = 0;
        context_deactivate();
        flush_pending_contexts();
        return OA_THREAD_OK;
    }
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        if (old) {
            old->cpu = (int)slot;
        }
        return OA_THREAD_EINVAL;
    }
    if (old != t && t->context && !context_activate(t->context)) {
        g_current[slot] = old;
        if (old) {
            old->cpu = (int)slot;
        }
        return OA_THREAD_EINVAL;
    }
    g_current[slot] = t;
    t->cpu = (int)slot;
    t->last_cpu = (int)slot;
    flush_pending_contexts();
    return OA_THREAD_OK;
}

void *thread_switch_to(oa_tid_t tid) {
    if (thread_set_current(tid) != OA_THREAD_OK) {
        return 0;
    }
    return thread_frame(tid);
}

void *thread_frame(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t && t->context ? context_frame(t->context) : 0;
}

int thread_set_frame(oa_tid_t tid, void *frame) {
    oa_thread_t *t = find_thread(tid);
    if (!t || !t->context || !frame) {
        return OA_THREAD_EINVAL;
    }
    return context_bind_frame(t->context, frame) == OA_CONTEXT_OK
               ? OA_THREAD_OK
               : OA_THREAD_EINVAL;
}

int thread_set_result(oa_tid_t tid, unsigned long value) {
    oa_thread_t *t = find_thread(tid);
    if (!t || !t->context) {
        return OA_THREAD_EINVAL;
    }
    return context_set_reg(t->context, OA_CONTEXT_REG_RETURN, value) ==
                   OA_CONTEXT_OK
               ? OA_THREAD_OK
               : OA_THREAD_EINVAL;
}

struct oa_context *thread_context(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t ? t->context : 0;
}

int thread_set_tls(oa_tid_t tid, unsigned long tls) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    if (t->context && context_set_tls(t->context, tls) != OA_CONTEXT_OK) {
        return OA_THREAD_EINVAL;
    }
    t->tls = tls;
    return OA_THREAD_OK;
}

unsigned long thread_tls(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t ? t->tls : 0UL;
}

int thread_set_name(oa_tid_t tid, const char *name) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    strncpy(t->name, name ? name : "", OA_THREAD_NAME_MAX - 1);
    t->name[OA_THREAD_NAME_MAX - 1] = 0;
    return OA_THREAD_OK;
}

const char *thread_name(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t ? t->name : "";
}

int thread_info(oa_tid_t tid, oa_thread_info_t *info) {
    oa_thread_t *t = find_thread(tid);
    if (!t || !info) {
        return OA_THREAD_EINVAL;
    }
    memset(info, 0, sizeof(*info));
    info->tid = t->tid;
    info->tgid = t->tgid;
    info->state = t->state;
    info->cpu = t->cpu >= 0 ? t->cpu : t->last_cpu;
    info->exit_code = t->exit_code;
    info->flags = t->flags;
    info->detached = t->detached;
    info->tls = t->tls;
    strncpy(info->name, t->name, OA_THREAD_NAME_MAX - 1);
    info->name[OA_THREAD_NAME_MAX - 1] = 0;
    return OA_THREAD_OK;
}

oa_tid_t thread_first(void) {
    return g_head ? g_head->tid : 0;
}

oa_tid_t thread_next(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t && t->next ? t->next->tid : 0;
}

int thread_is_runnable(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t && t->state == OA_THREAD_STATE_RUNNABLE;
}

int thread_is_blocked(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t && t->state == OA_THREAD_STATE_BLOCKED;
}

int thread_is_available(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t || t->state != OA_THREAD_STATE_RUNNABLE) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    if (t->cpu >= 0 && t->cpu != (int)cpu) {
        return 0;
    }
    if (t->affinity < 0) {
        return cpu == 0;
    }
    return (unsigned int)t->affinity == cpu;
}

int thread_block(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t || t->state != OA_THREAD_STATE_RUNNABLE) {
        return OA_THREAD_EINVAL;
    }
    t->state = OA_THREAD_STATE_BLOCKED;
    return OA_THREAD_OK;
}

int thread_wake(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t || t->state != OA_THREAD_STATE_BLOCKED) {
        return OA_THREAD_EINVAL;
    }
    t->state = OA_THREAD_STATE_RUNNABLE;
    return OA_THREAD_OK;
}

int thread_stop(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    if (t->state == OA_THREAD_STATE_RUNNABLE) {
        t->state = OA_THREAD_STATE_BLOCKED;
        t->stopped = 1;
    }
    return OA_THREAD_OK;
}

int thread_continue(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    if (t->stopped) {
        t->stopped = 0;
        if (t->state == OA_THREAD_STATE_BLOCKED) {
            t->state = OA_THREAD_STATE_RUNNABLE;
        }
    }
    return OA_THREAD_OK;
}

int thread_affinity(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t ? t->affinity : OA_THREAD_EINVAL;
}

int thread_set_affinity(oa_tid_t tid, int cpu) {
    oa_thread_t *t = find_thread(tid);
    if (!t || cpu < -1 || cpu >= OA_THREAD_CPUS) {
        return OA_THREAD_EINVAL;
    }
    t->affinity = cpu;
    return OA_THREAD_OK;
}

int thread_priority(oa_tid_t tid) {
    oa_thread_t *t = find_thread(tid);
    return t ? t->priority : 0;
}

int thread_set_priority(oa_tid_t tid, int priority) {
    oa_thread_t *t = find_thread(tid);
    if (!t) {
        return OA_THREAD_EINVAL;
    }
    t->priority = priority;
    return OA_THREAD_OK;
}

oa_tid_t thread_next_runnable(oa_tid_t current) {
    if (!g_head) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    oa_thread_t *cur = find_thread(current);
    oa_thread_t *start = cur && cur->next ? cur->next : g_head;
    oa_thread_t *t = start;
    do {
        if (thread_is_available(t->tid) && t->cpu != (int)cpu) {
            return t->tid;
        }
        t = t->next ? t->next : g_head;
    } while (t != start);
    return 0;
}
