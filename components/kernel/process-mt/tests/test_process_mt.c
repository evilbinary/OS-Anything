/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for process-mt: a process.v1 implementation backed by the
 * real thread.v1 component and minimal context/aspace/PMM/CPU/timer stubs.
 */

#include <stdio.h>
#include <string.h>

#include "process_mt.h"
#include "thread.h"
#include "context.h"
#include "aspace.h"
#include "cpu.h"
#include "pmm.h"
#include "timer.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* ---- minimal PMM page allocator ----------------------------------------- */
#define MOCK_PAGES 256
static unsigned char g_pages[MOCK_PAGES][4096] __attribute__((aligned(16)));
static unsigned long g_page_next;

void *pmm_alloc(void) {
    if (g_page_next >= MOCK_PAGES) {
        return 0;
    }
    return g_pages[g_page_next++];
}

void *pmm_alloc_contiguous(unsigned long pages) {
    if (pages == 0 || g_page_next + pages > MOCK_PAGES) {
        return 0;
    }
    void *base = g_pages[g_page_next];
    g_page_next += pages;
    return base;
}

void pmm_free(void *page) {
    (void)page;
}

/* ---- fake context.v1 provider ------------------------------------------- */
#define MAX_CTX 64
typedef struct fake_context {
    int used;
    int active;
    void *frame;
    void *aspace;
    void *kernel_stack;
    unsigned long kernel_stack_size;
    void *user_stack_top;
    thread_entry_t entry;
    void *arg;
    unsigned int flags;
    unsigned long tls;
    unsigned long regs[OA_CONTEXT_REG_COUNT];
} fake_context_t;

static fake_context_t g_ctx[MAX_CTX];
static fake_context_t *g_active_ctx;
static int g_ctx_initialized;
static int g_ctx_cloned;
static oa_context_aspace_switch_t g_aspace_switch;
static void *g_switched_aspace;

static fake_context_t *mock_ctx_alloc(void) {
    for (int i = 0; i < MAX_CTX; i++) {
        if (!g_ctx[i].used) {
            memset(&g_ctx[i], 0, sizeof(g_ctx[i]));
            g_ctx[i].used = 1;
            g_ctx[i].frame = &g_ctx[i].regs[0];
            return &g_ctx[i];
        }
    }
    return 0;
}

int context_init(void) {
    if (g_ctx_initialized) {
        return OA_CONTEXT_EBUSY;
    }
    g_ctx_initialized = 1;
    return OA_CONTEXT_OK;
}

int context_create_user(oa_context_entry_t entry,
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size,
                        void *aspace,
                        unsigned int flags,
                        oa_context_t *out) {
    if (!entry || !user_stack_top || !kernel_stack || !out ||
        kernel_stack_size < 4096) {
        return OA_CONTEXT_EINVAL;
    }
    fake_context_t *ctx = mock_ctx_alloc();
    if (!ctx) {
        return OA_CONTEXT_ENOSPC;
    }
    ctx->aspace = aspace;
    ctx->kernel_stack = kernel_stack;
    ctx->kernel_stack_size = kernel_stack_size;
    ctx->user_stack_top = user_stack_top;
    ctx->entry = (thread_entry_t)entry;
    ctx->arg = arg;
    ctx->flags = flags;
    *out = (oa_context_t)ctx;
    return OA_CONTEXT_OK;
}

int context_clone(oa_context_t parent,
                  void *kernel_stack,
                  unsigned long kernel_stack_size,
                  void *aspace,
                  oa_context_t *out) {
    fake_context_t *src = (fake_context_t *)parent;
    if (!src || !src->used || !kernel_stack || kernel_stack_size < 4096 ||
        !out) {
        return OA_CONTEXT_EINVAL;
    }
    fake_context_t *ctx = mock_ctx_alloc();
    if (!ctx) {
        return OA_CONTEXT_ENOSPC;
    }
    int frame_is_regs = src->frame == &src->regs[0];
    *ctx = *src;
    ctx->used = 1;
    ctx->active = 0;
    ctx->frame = frame_is_regs ? &ctx->regs[0] : src->frame;
    ctx->kernel_stack = kernel_stack;
    ctx->kernel_stack_size = kernel_stack_size;
    if (aspace) {
        ctx->aspace = aspace;
    }
    ctx->regs[OA_CONTEXT_REG_RETURN] = 0;
    g_ctx_cloned++;
    *out = (oa_context_t)ctx;
    return OA_CONTEXT_OK;
}

void *context_activate(oa_context_t next) {
    fake_context_t *ctx = (fake_context_t *)next;
    if (!ctx || !ctx->used) {
        return 0;
    }
    if (g_active_ctx && g_active_ctx != ctx) {
        g_active_ctx->active = 0;
    }
    g_active_ctx = ctx;
    ctx->active = 1;
    return ctx->frame;
}

void context_deactivate(void) {
    if (g_active_ctx) {
        g_active_ctx->active = 0;
        g_active_ctx = 0;
    }
}

int context_destroy(oa_context_t ctx) {
    fake_context_t *c = (fake_context_t *)ctx;
    if (!c || !c->used || c == g_active_ctx) {
        return OA_CONTEXT_EBUSY;
    }
    c->used = 0;
    return OA_CONTEXT_OK;
}

void *context_frame(oa_context_t ctx) {
    fake_context_t *c = (fake_context_t *)ctx;
    return c && c->used ? c->frame : 0;
}

int context_bind_frame(oa_context_t ctx, void *frame) {
    fake_context_t *c = (fake_context_t *)ctx;
    if (!c || !c->used || !frame) {
        return OA_CONTEXT_EINVAL;
    }
    c->frame = frame;
    return OA_CONTEXT_OK;
}

int context_set_reg(oa_context_t ctx, unsigned int reg, unsigned long value) {
    fake_context_t *c = (fake_context_t *)ctx;
    if (!c || !c->used || reg >= OA_CONTEXT_REG_COUNT) {
        return OA_CONTEXT_EINVAL;
    }
    c->regs[reg] = value;
    return OA_CONTEXT_OK;
}

int context_bind_aspace(oa_context_t ctx, void *aspace) {
    fake_context_t *c = (fake_context_t *)ctx;
    if (!c || !c->used) {
        return OA_CONTEXT_EINVAL;
    }
    c->aspace = aspace;
    return OA_CONTEXT_OK;
}

int context_set_tls(oa_context_t ctx, unsigned long tls) {
    fake_context_t *c = (fake_context_t *)ctx;
    if (!c || !c->used) {
        return OA_CONTEXT_EINVAL;
    }
    c->tls = tls;
    return OA_CONTEXT_OK;
}

unsigned long context_get_tls(oa_context_t ctx) {
    fake_context_t *c = (fake_context_t *)ctx;
    return c && c->used ? c->tls : 0UL;
}

void context_set_aspace_switch(oa_context_aspace_switch_t fn) {
    g_aspace_switch = fn;
}

/* ---- fake aspace / cpu / timer ------------------------------------------ */
int aspace_destroy(oa_aspace_t space) {
    (void)space;
    return 0;
}

int aspace_switch(oa_aspace_t space) {
    g_switched_aspace = space;
    return 0;
}

unsigned long aspace_memory_bytes(oa_aspace_t space) {
    return space ? 0x2000UL : 0UL;
}

unsigned int cpu_id(void) {
    return 0;
}

void cpu_irq_disable(void) {
}

void cpu_irq_enable(void) {
}

static void (*g_wfi_hook)(void);

void cpu_wfi(void) {
    if (g_wfi_hook) {
        void (*fn)(void) = g_wfi_hook;
        g_wfi_hook = 0;
        fn();
    }
}

static unsigned long long g_ticks;

unsigned long long timer_ticks(void) {
    return g_ticks;
}

/* ---- helpers ------------------------------------------------------------- */
static void task_main(void *arg) {
    (void)arg;
}

static unsigned char g_user_stack_a[4096] __attribute__((aligned(16)));
static unsigned char g_user_stack_b[4096] __attribute__((aligned(16)));
static unsigned char g_kernel_stack[4096] __attribute__((aligned(16)));
static unsigned long g_frames[8];

static void mock_reset(void) {
    for (int i = 0; i < MAX_CTX; i++) {
        memset(&g_ctx[i], 0, sizeof(g_ctx[i]));
    }
    g_active_ctx = 0;
    g_ctx_initialized = 0;
    g_ctx_cloned = 0;
    g_aspace_switch = 0;
    g_switched_aspace = 0;
    g_wfi_hook = 0;
    g_page_next = 0;
    g_ticks = 100;
}

static void test_create_and_threads(void) {
    mock_reset();
    CHECK(process_mt_init() == 0);
    CHECK(process_mt_count() == 0);
    CHECK(process_mt_first() == 0);
    CHECK(process_mt_current() == 0);
    CHECK(g_aspace_switch != 0);

    process_mt_pid_t p1 = process_mt_create(task_main, (void *)0x11, g_user_stack_a,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p1 == 1);
    CHECK(process_mt_count() == 1);
    CHECK(process_mt_first() == 1);
    CHECK(process_mt_next(1) == 0);
    CHECK(thread_count() == 1);
    oa_thread_info_t ti;
    CHECK(thread_info(1, &ti) == OA_THREAD_OK);
    CHECK(ti.tgid == 1);
    CHECK(ti.state == OA_THREAD_STATE_RUNNABLE);
    CHECK((ti.flags & (OA_THREAD_FLAG_KERNEL | OA_THREAD_FLAG_FPU)) ==
          (OA_THREAD_FLAG_KERNEL | OA_THREAD_FLAG_FPU));

    process_mt_info_t info;
    CHECK(process_mt_info(p1, &info) == 0);
    CHECK(info.pid == 1);
    CHECK(info.parent == 0);
    CHECK(info.level == OA_PROCESS_MT_LEVEL_KERNEL);
    CHECK(info.state == 1);
    CHECK(info.mem_bytes == 0);

    CHECK(process_mt_set_name(p1, "proc1") == 0);
    CHECK(strcmp(process_mt_name(p1), "proc1") == 0);
    CHECK(strcmp(thread_name(1), "proc1") == 0);

    oa_context_t ctx1 = process_mt_context(p1);
    CHECK(ctx1 != 0);
    CHECK(process_mt_set_user_args(p1, 3UL, 0x100UL, 0x200UL) == 0);
    fake_context_t *fc1 = (fake_context_t *)ctx1;
    CHECK(fc1->regs[OA_CONTEXT_REG_ARG0] == 3UL);
    CHECK(fc1->regs[OA_CONTEXT_REG_ARG1] == 0x100UL);
    CHECK(fc1->regs[OA_CONTEXT_REG_ARG2] == 0x200UL);
    CHECK(process_mt_set_result(p1, 0x77UL) == 0);
    CHECK(fc1->regs[OA_CONTEXT_REG_RETURN] == 0x77UL);
    CHECK(process_mt_set_frame(p1, &g_frames[0]) == 0);
    CHECK(process_mt_frame(p1) == &g_frames[0]);

    CHECK(process_mt_set_current(p1) == 0);
    CHECK(process_mt_current() == p1);
    CHECK(thread_current() == 1);
    CHECK(process_mt_running_cpu(p1) == 0);
    CHECK(process_mt_set_frame(p1, &g_frames[1]) == 0);
    CHECK(thread_frame(1) == &g_frames[1]);
    CHECK(process_mt_set_result(p1, 0x88UL) == 0);
    CHECK(fc1->regs[OA_CONTEXT_REG_RETURN] == 0x88UL);

    /* Extra thread in the same process is scheduled through thread.v1. */
    oa_tid_t t2 = thread_create_user(
        p1, task_main, 0, g_user_stack_b, 0,
        OA_THREAD_FLAG_USER | OA_THREAD_FLAG_DETACHED);
    CHECK(t2 == 2);
    CHECK(thread_count() == 2);
    CHECK(thread_set_current(t2) == OA_THREAD_OK);
    CHECK(process_mt_current() == p1);
    CHECK(process_mt_set_frame(p1, &g_frames[2]) == 0);
    CHECK(thread_frame(2) == &g_frames[2]);
    CHECK(thread_frame(1) == &g_frames[1]);
    CHECK(thread_switch_to(1) == &g_frames[1]);
    CHECK(process_mt_set_current(0) == 0);
    CHECK(process_mt_current() == 0);

    process_mt_pid_t p2 = process_mt_create_user(task_main, (void *)0x22,
                                      g_user_stack_b, (void *)0x5000);
    CHECK(p2 == 2);
    CHECK(process_mt_aspace(p2) == (void *)0x5000);
    CHECK(process_mt_info(p2, &info) == 0);
    CHECK(info.level == OA_PROCESS_MT_LEVEL_USER);
    CHECK(info.mem_bytes == 0x2000UL);
    oa_context_t ctx2 = process_mt_context(p2);
    CHECK(ctx2 != 0);
    fake_context_t *fc2 = (fake_context_t *)ctx2;
    CHECK(fc2->aspace == (void *)0x5000);
    CHECK(fc2->kernel_stack_size == 8192UL);
    CHECK((fc2->flags & OA_CONTEXT_FLAG_ASPACE) != 0);
    CHECK((fc2->flags & OA_CONTEXT_FLAG_USER) != 0);
    CHECK(thread_info(3, &ti) == OA_THREAD_OK);
    CHECK(ti.tgid == p2);

    /* set_aspace updates every thread of the process. */
    CHECK(process_mt_set_aspace(p2, (void *)0x7000) == 0);
    CHECK(process_mt_aspace(p2) == (void *)0x7000);
    CHECK(fc2->aspace == (void *)0x7000);

    CHECK(process_mt_set_name(p2, "user") == 0);
    CHECK(process_mt_set_result(p2, 0x55UL) == 0);
    process_mt_pid_t child = process_mt_fork(p2, (void *)0x6000);
    CHECK(child == 3);
    CHECK(process_mt_aspace(child) == (void *)0x6000);
    CHECK(process_mt_info(child, &info) == 0);
    CHECK(info.parent == p2);
    CHECK(info.level == OA_PROCESS_MT_LEVEL_USER);
    CHECK(strcmp(process_mt_name(child), "user") == 0);
    oa_thread_info_t child_ti;
    oa_tid_t child_tid = 0;
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        if (thread_info(tid, &child_ti) == OA_THREAD_OK &&
            child_ti.tgid == child) {
            child_tid = tid;
        }
    }
    CHECK(child_tid > 0);
    oa_context_t child_ctx = thread_context(child_tid);
    CHECK(child_ctx != 0 && child_ctx != ctx2);
    CHECK(((fake_context_t *)child_ctx)->aspace == (void *)0x6000);
    CHECK(((fake_context_t *)child_ctx)->regs[OA_CONTEXT_REG_RETURN] == 0);
    CHECK(g_ctx_cloned == 1);

    CHECK(process_mt_count() == 3);
    CHECK(process_mt_first() == child);
    CHECK(process_mt_next(child) == p2);
    CHECK(process_mt_next(p2) == p1);
    CHECK(process_mt_next(p1) == 0);
}

static void test_block_stop_affinity_kill(void) {
    mock_reset();
    CHECK(process_mt_init() == 0);
    process_mt_pid_t p1 = process_mt_create(task_main, 0, g_user_stack_a,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p1 == 1);
    process_mt_pid_t p2 = process_mt_create(task_main, 0, g_user_stack_b,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p2 == 2);

    CHECK(process_mt_block(p1, 0) == 0);
    CHECK(process_mt_is_blocked(p1) == 1);
    CHECK(process_mt_is_runnable(p1) == 0);
    CHECK(process_mt_is_available(p1) == 0);
    CHECK(thread_is_blocked(1) == 1);
    CHECK(process_mt_wake(p1) == 0);
    CHECK(process_mt_is_runnable(p1) == 1);
    CHECK(thread_is_runnable(1) == 1);

    CHECK(process_mt_affinity(p1) == -1);
    CHECK(process_mt_set_affinity(p1, 1) == 0);
    CHECK(process_mt_affinity(p1) == 1);
    CHECK(thread_affinity(1) == 1);
    CHECK(thread_is_available(1) == 0);
    CHECK(process_mt_is_available(p1) == 0);
    CHECK(process_mt_set_affinity(p1, -1) == 0);
    CHECK(thread_is_available(1) == 1);
    CHECK(process_mt_set_affinity(p1, 8) == -22);
    CHECK(process_mt_set_current(p2) == 0);
    CHECK(process_mt_current() == p2);
    CHECK(process_mt_running_cpu(p2) == 0);
    CHECK(process_mt_running_cpu(p1) == -1);
    CHECK(process_mt_set_current(0) == 0);

    CHECK(process_mt_stop(p1) == 0);
    CHECK(process_mt_is_stopped(p1) == 1);
    CHECK(process_mt_is_runnable(p1) == 0);
    CHECK(thread_is_blocked(1) == 1);
    CHECK(process_mt_continue(p1) == 0);
    CHECK(process_mt_is_stopped(p1) == 0);
    CHECK(process_mt_is_runnable(p1) == 1);
    CHECK(thread_is_runnable(1) == 1);

    CHECK(process_mt_mark_kill(p1) == 0);
    CHECK(process_mt_kill_pending(p1) == 1);
    CHECK(process_mt_is_available(p1) == 0);
    CHECK(process_mt_kill_pending(p2) == 0);
}

static void test_wait_events_sleep_exit(void) {
    mock_reset();
    CHECK(process_mt_init() == 0);
    process_mt_pid_t p1 = process_mt_create(task_main, 0, g_user_stack_a,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p1 == 1);
    CHECK(process_mt_set_current(p1) == 0);
    process_mt_pid_t p2 = process_mt_create(task_main, 0, g_user_stack_b,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p2 == 2);

    int code = -1;
    CHECK(process_mt_try_wait(p2, &code) == -11);
    CHECK(process_mt_set_parent(p2, p1) == 0);
    CHECK(process_mt_exit(p2, 7) == 0);
    CHECK(process_mt_is_runnable(p2) == 0);
    CHECK(process_mt_is_blocked(p2) == 0);
    CHECK(process_mt_exit_code(p2) == 7);
    CHECK(thread_is_runnable(2) == 0);
    CHECK(process_mt_try_wait(p2, &code) == p2);
    CHECK(code == 7);
    CHECK(process_mt_count() == 1);

    process_mt_info_t info;
    CHECK(process_mt_info(p2, &info) == -22);
    CHECK(process_mt_wait(p2, &code) == 0);

    /* wait(0) reaps any child while current process is p1. */
    process_mt_pid_t p3 = process_mt_create(task_main, 0, g_user_stack_b,
                                 g_kernel_stack, sizeof(g_kernel_stack));
    CHECK(p3 == 2);
    CHECK(process_mt_exit(p3, 9) == 0);
    CHECK(process_mt_wait(0, &code) == p3);
    CHECK(code == 9);
    CHECK(process_mt_count() == 1);
    CHECK(process_mt_try_wait(0, &code) == -10);

    /* Events and sleep integrate with thread blocked/runnable states. */
    CHECK(process_mt_set_wait_mask(p1, 0x3UL) == 0);
    CHECK(process_mt_raise_event(p1, 0x1UL) == 0);
    CHECK(process_mt_take_events(p1, 0x1UL) == 0x1UL);
    CHECK(process_mt_block(p1, 0) == 0);
    CHECK(thread_is_blocked(1) == 1);
    CHECK(process_mt_set_wait_mask(p1, 0x2UL) == 0);
    CHECK(process_mt_raise_event(p1, 0x2UL) == 0);
    CHECK(process_mt_is_runnable(p1) == 1);
    CHECK(thread_is_runnable(1) == 1);

    g_ticks = 100;
    CHECK(process_mt_sleep_ticks(p1, 5) == 0);
    CHECK(process_mt_is_blocked(p1) == 1);
    CHECK(thread_is_blocked(1) == 1);
    CHECK(process_mt_wake_expired(104) == 0);
    CHECK(process_mt_wake_expired(105) == 1);
    CHECK(process_mt_is_runnable(p1) == 1);
    CHECK(thread_is_runnable(1) == 1);

    /* Process exit marks all threads in the tgid and wait reclaims them. */
    oa_tid_t extra = thread_create_user(
        p1, task_main, 0, g_user_stack_b, 0,
        OA_THREAD_FLAG_USER | OA_THREAD_FLAG_DETACHED);
    CHECK(extra > 0);
    CHECK(process_mt_exit(p1, 11) == 0);
    oa_thread_info_t ti;
    CHECK(thread_info(1, &ti) == OA_THREAD_OK);
    CHECK(ti.state == OA_THREAD_STATE_EXITED);
    CHECK(process_mt_set_current(0) == 0);
    CHECK(process_mt_wait(p1, &code) == p1);
    CHECK(code == 11);
    CHECK(process_mt_count() == 0);
    CHECK(thread_count() == 0);
    CHECK(g_switched_aspace == 0);
}

static oa_tid_t g_hook_target_tid;
static process_mt_pid_t g_hook_target_pid;

static void exit_target_hook(void) {
    CHECK(process_mt_thread_exit(g_hook_target_tid, 33) == 0);
}

static void exit_child_hook(void) {
    CHECK(process_mt_exit(g_hook_target_pid, 44) == 0);
}

static void test_thread_api_and_blocking(void) {
    mock_reset();
    CHECK(process_mt_init() == 0);
    process_mt_pid_t p1 = process_mt_create(
        task_main, 0, g_user_stack_a, g_kernel_stack,
        sizeof(g_kernel_stack));
    CHECK(p1 == 1);
    CHECK(process_mt_set_current(p1) == 0);
    CHECK(process_mt_thread_current() == 1);
    CHECK(thread_current() == 1);

    CHECK(process_mt_thread_set_tls(1, 0x7000UL) == 0);
    CHECK(process_mt_thread_tls(1) == 0x7000UL);
    fake_context_t *main_ctx =
        (fake_context_t *)thread_context((oa_tid_t)1);
    CHECK(main_ctx && main_ctx->tls == 0x7000UL);
    CHECK(process_mt_thread_tls(99) == 0UL);
    CHECK(process_mt_thread_set_tls(99, 1) == -22);

    process_mt_tid_t w1 = process_mt_thread_create_user(
        p1, task_main, (void *)0x11, g_user_stack_b,
        OA_PROCESS_MT_THREAD_FLAG_NONE);
    CHECK(w1 > 1);
    oa_thread_info_t ti;
    CHECK(thread_info((oa_tid_t)w1, &ti) == OA_THREAD_OK);
    CHECK(ti.tgid == p1);
    CHECK(ti.detached == 0);
    CHECK((ti.flags & OA_THREAD_FLAG_KERNEL) != 0);
    CHECK(process_mt_thread_tls(w1) == 0UL);

    process_mt_tid_t w2 = process_mt_thread_create(
        p1, task_main, 0, g_user_stack_b, g_kernel_stack,
        sizeof(g_kernel_stack), OA_PROCESS_MT_THREAD_FLAG_DETACHED);
    CHECK(w2 > 1 && w2 != w1);
    CHECK(thread_info((oa_tid_t)w2, &ti) == OA_THREAD_OK);
    CHECK(ti.tgid == p1);
    CHECK(ti.detached == 1);
    fake_context_t *w2ctx =
        (fake_context_t *)thread_context((oa_tid_t)w2);
    CHECK(w2ctx && w2ctx->kernel_stack == g_kernel_stack);
    CHECK(process_mt_thread_detach(w2) == 0);
    CHECK(process_mt_thread_detach(99) == -22);

    CHECK(process_mt_thread_create_user(
              p1, task_main, 0, g_user_stack_b, (1u << 10)) ==
          OA_PROCESS_MT_EINVAL);
    CHECK(process_mt_thread_create_user(
              99, task_main, 0, g_user_stack_b, 0) ==
          OA_PROCESS_MT_EINVAL);
    CHECK(process_mt_thread_create(
              p1, task_main, 0, g_user_stack_b, g_kernel_stack, 1024, 0) ==
          OA_PROCESS_MT_EINVAL);

    CHECK(process_mt_thread_exit(w2, 5) == 0);
    CHECK(thread_info((oa_tid_t)w2, &ti) != OA_THREAD_OK);
    CHECK(process_mt_thread_exit(99, 0) == -22);

    /* Blocking join: hook simulates the target exiting while we wait. */
    process_mt_tid_t target = process_mt_thread_create_user(
        p1, task_main, 0, g_user_stack_b, 0);
    CHECK(target > 1);
    g_hook_target_tid = (oa_tid_t)target;
    g_wfi_hook = exit_target_hook;
    int code = -1;
    CHECK(process_mt_thread_join(target, &code) == 0);
    CHECK(code == 33);
    CHECK(g_wfi_hook == 0);
    CHECK(process_mt_thread_current() == 1);
    CHECK(thread_current() == 1);
    CHECK(thread_is_runnable(1) == 1);
    CHECK(process_mt_thread_join(target, &code) == OA_PROCESS_MT_EINVAL);
    CHECK(process_mt_thread_join(1, &code) == OA_PROCESS_MT_EINVAL);

    /* Non-current context join returns EAGAIN when target is still alive. */
    CHECK(process_mt_set_current(0) == 0);
    process_mt_tid_t pending = process_mt_thread_create_user(
        p1, task_main, 0, g_user_stack_b, 0);
    CHECK(pending > 1);
    CHECK(process_mt_thread_join(pending, &code) == OA_PROCESS_MT_EAGAIN);
    CHECK(process_mt_thread_exit(pending, 6) == 0);
    CHECK(process_mt_thread_join(pending, &code) == 0);
    CHECK(code == 6);

    /* User process worker inherits process aspace and ASPACE flag. */
    process_mt_pid_t p2 = process_mt_create_user(
        task_main, 0, g_user_stack_a, (void *)0x5000);
    CHECK(p2 == 2);
    process_mt_tid_t uworker = process_mt_thread_create_user(
        p2, task_main, 0, g_user_stack_b, OA_PROCESS_MT_THREAD_FLAG_DETACHED);
    CHECK(uworker > 1);
    CHECK(thread_info((oa_tid_t)uworker, &ti) == OA_THREAD_OK);
    CHECK(ti.tgid == p2);
    CHECK(ti.detached == 1);
    CHECK((ti.flags & OA_THREAD_FLAG_ASPACE) != 0);
    fake_context_t *uctx =
        (fake_context_t *)thread_context((oa_tid_t)uworker);
    CHECK(uctx && uctx->aspace == (void *)0x5000);
}

static void test_blocking_wait(void) {
    mock_reset();
    CHECK(process_mt_init() == 0);
    process_mt_pid_t p1 = process_mt_create(
        task_main, 0, g_user_stack_a, g_kernel_stack,
        sizeof(g_kernel_stack));
    CHECK(p1 == 1);
    CHECK(process_mt_set_current(p1) == 0);
    process_mt_pid_t child = process_mt_create_user(
        task_main, 0, g_user_stack_b, (void *)0x6000);
    CHECK(child == 2);
    g_hook_target_pid = child;
    g_wfi_hook = exit_child_hook;
    int code = -1;
    CHECK(process_mt_wait_block(child, &code) == child);
    CHECK(code == 44);
    CHECK(g_wfi_hook == 0);
    CHECK(process_mt_thread_current() == 1);
    CHECK(thread_is_runnable(1) == 1);
    CHECK(process_mt_wait_block(99, &code) == OA_PROCESS_MT_EINVAL);
    CHECK(process_mt_wait_block(0, &code) == 0);
}

int main(void) {
    test_create_and_threads();
    test_block_stop_affinity_kill();
    test_wait_events_sleep_exit();
    test_thread_api_and_blocking();
    test_blocking_wait();
    if (failures) {
        printf("process-mt: %d test(s) failed\n", failures);
        return 1;
    }
    printf("process-mt: all tests passed\n");
    return 0;
}
