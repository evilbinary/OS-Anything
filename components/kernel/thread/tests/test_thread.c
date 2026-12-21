/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for the kernel thread table (thread.v1).
 */

#include <stdio.h>
#include <string.h>

#include "thread.h"
#include "context.h"
#include "cpu.h"
#include "pmm.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* ---- minimal PMM page allocator ----------------------------------------- */
#define MOCK_PAGES 64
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
#define MAX_CTX 32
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
    unsigned long return_value;
    unsigned long tls;
    unsigned long regs[4];
} fake_context_t;

static fake_context_t g_ctx[MAX_CTX];
static fake_context_t *g_active_ctx;
static int g_ctx_initialized;

static void *mock_ctx_alloc(void) {
    for (int i = 0; i < MAX_CTX; i++) {
        if (!g_ctx[i].used) {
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
    ctx->frame = &ctx->regs[0];
    ctx->aspace = aspace;
    ctx->kernel_stack = kernel_stack;
    ctx->kernel_stack_size = kernel_stack_size;
    ctx->user_stack_top = user_stack_top;
    ctx->entry = (thread_entry_t)entry;
    ctx->arg = arg;
    ctx->flags = flags;
    ctx->return_value = 0;
    ctx->tls = 0;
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
    *ctx = *src;
    ctx->used = 1;
    ctx->active = 0;
    ctx->frame = &ctx->regs[0];
    ctx->kernel_stack = kernel_stack;
    ctx->kernel_stack_size = kernel_stack_size;
    if (aspace) {
        ctx->aspace = aspace;
    }
    ctx->return_value = 0;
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
    if (!c || !c->used) {
        return OA_CONTEXT_EINVAL;
    }
    if (reg == OA_CONTEXT_REG_RETURN) {
        c->return_value = value;
        return OA_CONTEXT_OK;
    }
    return OA_CONTEXT_EINVAL;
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

/* ---- fake cpu ----------------------------------------------------------- */
unsigned int cpu_id(void) {
    return 0;
}

static void task_main(void *arg) {
    (void)arg;
}

static void mock_reset(void) {
    for (int i = 0; i < MAX_CTX; i++) {
        g_ctx[i].used = 0;
        g_ctx[i].active = 0;
    }
    g_active_ctx = 0;
    g_ctx_initialized = 0;
    g_page_next = 0;
}

static unsigned char g_user_stack_a[4096] __attribute__((aligned(16)));
static unsigned char g_user_stack_b[4096] __attribute__((aligned(16)));
static unsigned char g_kernel_stack[4096] __attribute__((aligned(16)));

static void test_create_and_info(void) {
    mock_reset();
    CHECK(thread_init() == OA_THREAD_OK);
    CHECK(thread_current() == 0);
    CHECK(thread_count() == 0);
    CHECK(thread_first() == 0);

    int token = 0x1234;
    oa_tid_t tid = thread_create(10, task_main, &token, g_user_stack_a,
                                 g_kernel_stack, sizeof(g_kernel_stack),
                                 (void *)0x55, OA_THREAD_FLAG_USER |
                                     OA_THREAD_FLAG_FPU |
                                     OA_THREAD_FLAG_ASPACE);
    CHECK(tid == 1);
    CHECK(thread_count() == 1);
    CHECK(thread_first() == 1);
    CHECK(thread_next(1) == 0);
    CHECK(thread_is_runnable(tid) == 1);
    CHECK(thread_is_available(tid) == 1);
    CHECK(thread_affinity(tid) == -1);
    CHECK(thread_tls(tid) == 0);
    CHECK(thread_name(tid)[0] == 0);

    fake_context_t *ctx = (fake_context_t *)thread_context(tid);
    CHECK(ctx != 0);
    CHECK(ctx->entry == task_main);
    CHECK(ctx->arg == &token);
    CHECK(ctx->user_stack_top == g_user_stack_a);
    CHECK(ctx->kernel_stack == g_kernel_stack);
    CHECK(ctx->aspace == (void *)0x55);
    CHECK(ctx->flags == (OA_CONTEXT_FLAG_USER | OA_CONTEXT_FLAG_FPU |
                         OA_CONTEXT_FLAG_ASPACE));

    CHECK(thread_set_name(tid, "worker") == OA_THREAD_OK);
    CHECK(thread_set_tls(tid, 0x7000UL) == OA_THREAD_OK);
    CHECK(thread_tls(tid) == 0x7000UL);
    CHECK(ctx->tls == 0x7000UL);
    CHECK(context_get_tls((oa_context_t)ctx) == 0x7000UL);
    CHECK(thread_set_name(1, "abcdefghijklmnopqrstuvwxyz") == OA_THREAD_OK);
    CHECK(thread_name(tid)[OA_THREAD_NAME_MAX - 1] == 0);

    oa_thread_info_t info;
    CHECK(thread_info(tid, &info) == OA_THREAD_OK);
    CHECK(info.tid == tid);
    CHECK(info.tgid == 10);
    CHECK(info.state == OA_THREAD_STATE_RUNNABLE);
    CHECK(info.detached == 0);
    CHECK(info.tls == 0x7000UL);
    CHECK(info.flags == (OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU |
                         OA_THREAD_FLAG_ASPACE));

    CHECK(thread_set_current(tid) == OA_THREAD_OK);
    CHECK(thread_current() == tid);
    CHECK(thread_self() == tid);
    CHECK(ctx->active == 1);
    CHECK(thread_is_available(tid) == 1);
    CHECK(thread_set_current(0) == OA_THREAD_OK);
    CHECK(thread_current() == 0);
    CHECK(ctx->active == 0);

    oa_tid_t tid2 = thread_create(10, task_main, 0, g_user_stack_b,
                                  g_kernel_stack, sizeof(g_kernel_stack),
                                  (void *)0x55, OA_THREAD_FLAG_USER);
    CHECK(tid2 == 2);
    CHECK(thread_count() == 2);
    CHECK(thread_first() == 2);
    CHECK(thread_next(2) == 1);
    CHECK(thread_next(1) == 0);

    oa_tid_t user_tid = thread_create_user(10, task_main, 0, g_user_stack_b,
                                           (void *)0x55,
                                           OA_THREAD_FLAG_USER |
                                               OA_THREAD_FLAG_DETACHED);
    CHECK(user_tid == 3);
    fake_context_t *uctx = (fake_context_t *)thread_context(user_tid);
    CHECK(uctx != 0 && uctx->kernel_stack != g_kernel_stack);
    CHECK(uctx && uctx->kernel_stack_size == 8192UL);
    CHECK(uctx && (uctx->flags & OA_CONTEXT_FLAG_USER));

    /* Invalid creation requests. */
    CHECK(thread_create(10, 0, 0, g_user_stack_a, g_kernel_stack,
                        sizeof(g_kernel_stack), 0, 0) == OA_THREAD_EINVAL);
    CHECK(thread_create(10, task_main, 0, g_user_stack_a, g_kernel_stack,
                        1024, 0, 0) == OA_THREAD_EINVAL);
    CHECK(thread_create(10, task_main, 0, g_user_stack_a, g_kernel_stack,
                        sizeof(g_kernel_stack), 0, (1u << 30)) ==
          OA_THREAD_ENOTSUP);
}

static void test_exit_join_detach(void) {
    mock_reset();
    CHECK(thread_init() == OA_THREAD_OK);

    oa_tid_t t1 = thread_create(20, task_main, 0, g_user_stack_a,
                                g_kernel_stack, sizeof(g_kernel_stack), 0,
                                OA_THREAD_FLAG_NONE);
    oa_tid_t t2 = thread_create(20, task_main, 0, g_user_stack_b,
                                g_kernel_stack, sizeof(g_kernel_stack), 0,
                                OA_THREAD_FLAG_DETACHED);
    CHECK(t1 == 1 && t2 == 2);

    int code = 0;
    CHECK(thread_join(t1, &code) == OA_THREAD_EAGAIN);
    CHECK(thread_exit(t1, 42) == OA_THREAD_OK);
    CHECK(thread_is_runnable(t1) == 0);
    CHECK(thread_is_blocked(t1) == 0);
    CHECK(thread_join(t1, &code) == OA_THREAD_OK);
    CHECK(code == 42);
    CHECK(thread_count() == 1);
    CHECK(thread_join(t1, &code) == OA_THREAD_EINVAL);

    /* Detached exit is reclaimed by thread_reap. */
    CHECK(thread_exit(t2, 7) == OA_THREAD_OK);
    CHECK(thread_count() == 0);

    /* Detached thread exiting while current is deferred until switch away. */
    oa_tid_t t3 = thread_create(21, task_main, 0, g_user_stack_a,
                                g_kernel_stack, sizeof(g_kernel_stack), 0,
                                OA_THREAD_FLAG_DETACHED);
    CHECK(t3 == 1);
    CHECK(thread_set_current(t3) == OA_THREAD_OK);
    CHECK(thread_exit(t3, 9) == OA_THREAD_OK);
    CHECK(thread_count() == 1);
    CHECK(thread_reap() == 0);
    CHECK(thread_set_current(0) == OA_THREAD_OK);
    CHECK(thread_reap() == 1);
    CHECK(thread_count() == 0);

    /* Group exit marks all threads of the tgid. */
    oa_tid_t g1 = thread_create(30, task_main, 0, g_user_stack_a,
                                g_kernel_stack, sizeof(g_kernel_stack), 0, 0);
    oa_tid_t g2 = thread_create(30, task_main, 0, g_user_stack_b,
                                g_kernel_stack, sizeof(g_kernel_stack), 0,
                                OA_THREAD_FLAG_DETACHED);
    oa_tid_t other = thread_create(31, task_main, 0, g_user_stack_a,
                                   g_kernel_stack, sizeof(g_kernel_stack), 0, 0);
    CHECK(g1 > 0 && g2 > 0 && other > 0);
    CHECK(thread_exit_group(30, -3) == 2);
    CHECK(thread_is_runnable(other) == 1);
    CHECK(thread_join(g1, &code) == OA_THREAD_OK);
    CHECK(code == -3);
    CHECK(thread_count() == 1);
    CHECK(thread_exit_group(0, 0) == OA_THREAD_EINVAL);
}

static void test_current_and_frame(void) {
    mock_reset();
    CHECK(thread_init() == OA_THREAD_OK);

    oa_tid_t t1 = thread_create(40, task_main, 0, g_user_stack_a,
                                g_kernel_stack, sizeof(g_kernel_stack), 0, 0);
    oa_tid_t t2 = thread_create(40, task_main, 0, g_user_stack_b,
                                g_kernel_stack, sizeof(g_kernel_stack), 0, 0);
    CHECK(t1 == 1 && t2 == 2);

    fake_context_t *c1 = (fake_context_t *)thread_context(t1);
    fake_context_t *c2 = (fake_context_t *)thread_context(t2);
    CHECK(thread_switch_to(t1) == context_frame((oa_context_t)c1));
    CHECK(thread_current() == t1);
    CHECK(c1->active == 1);
    CHECK(thread_switch_to(t2) == context_frame((oa_context_t)c2));
    CHECK(thread_current() == t2);
    CHECK(c1->active == 0);
    CHECK(c2->active == 1);

    unsigned long frame_marker[8];
    CHECK(thread_set_frame(t2, frame_marker) == OA_THREAD_OK);
    CHECK(thread_frame(t2) == frame_marker);
    CHECK(thread_set_result(t2, 1234UL) == OA_THREAD_OK);
    CHECK(c2->return_value == 1234UL);
    CHECK(thread_set_frame(99, frame_marker) == OA_THREAD_EINVAL);
    CHECK(thread_set_current(99) == OA_THREAD_EINVAL);
    CHECK(thread_current() == t2);
    CHECK(c2->active == 1);
    CHECK(thread_set_current(0) == OA_THREAD_OK);
    CHECK(thread_current() == 0);

    /* Block/wake and affinity-driven runnable selection. */
    CHECK(thread_block(t1) == OA_THREAD_OK);
    CHECK(thread_is_blocked(t1) == 1);
    CHECK(thread_is_available(t1) == 0);
    CHECK(thread_wake(t1) == OA_THREAD_OK);
    CHECK(thread_is_runnable(t1) == 1);
    CHECK(thread_set_affinity(t1, 1) == OA_THREAD_OK);
    CHECK(thread_affinity(t1) == 1);
    CHECK(thread_is_available(t1) == 0);
    CHECK(thread_set_affinity(t1, -1) == OA_THREAD_OK);
    CHECK(thread_is_available(t1) == 1);
    CHECK(thread_next_runnable(t1) == t2);
    CHECK(thread_next_runnable(t2) == t1);
    CHECK(thread_set_affinity(t1, 8) == OA_THREAD_EINVAL);
}

static void test_clone(void) {
    mock_reset();
    CHECK(thread_init() == OA_THREAD_OK);

    oa_tid_t parent = thread_create(50, task_main, (void *)0x11,
                                    g_user_stack_a, g_kernel_stack,
                                    sizeof(g_kernel_stack), (void *)0x55,
                                    OA_THREAD_FLAG_USER |
                                        OA_THREAD_FLAG_FPU |
                                        OA_THREAD_FLAG_ASPACE);
    CHECK(parent == 1);
    CHECK(thread_set_tls(parent, 0x7000UL) == OA_THREAD_OK);
    CHECK(thread_set_name(parent, "parent") == OA_THREAD_OK);
    CHECK(thread_set_affinity(parent, 2) == OA_THREAD_OK);

    oa_tid_t child = thread_clone(parent, 51, g_kernel_stack,
                                  sizeof(g_kernel_stack), (void *)0x66,
                                  OA_THREAD_FLAG_DETACHED);
    CHECK(child == 2);
    fake_context_t *pctx = (fake_context_t *)thread_context(parent);
    fake_context_t *cctx = (fake_context_t *)thread_context(child);
    CHECK(cctx != 0 && cctx != pctx);
    CHECK(cctx && cctx->aspace == (void *)0x66);
    CHECK(cctx && cctx->kernel_stack == g_kernel_stack);
    CHECK(cctx && cctx->return_value == 0);
    CHECK(cctx && cctx->tls == 0x7000UL);
    oa_thread_info_t info;
    CHECK(thread_info(child, &info) == OA_THREAD_OK);
    CHECK(info.tgid == 51);
    CHECK(info.state == OA_THREAD_STATE_RUNNABLE);
    CHECK(info.detached == 1);
    CHECK(info.tls == 0x7000UL);
    CHECK(info.flags == (OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU |
                         OA_THREAD_FLAG_ASPACE |
                         OA_THREAD_FLAG_DETACHED));
    CHECK(thread_affinity(child) == 2);
    CHECK(strcmp(thread_name(child), "parent") == 0);

    oa_tid_t child_user = thread_clone_user(
        parent, 52, (void *)0x77,
        OA_THREAD_FLAG_USER | OA_THREAD_FLAG_FPU | OA_THREAD_FLAG_ASPACE);
    CHECK(child_user == 3);
    fake_context_t *uctx = (fake_context_t *)thread_context(child_user);
    CHECK(uctx != 0 && uctx->kernel_stack != g_kernel_stack);
    CHECK(uctx && uctx->kernel_stack_size == 8192UL);
    CHECK(uctx && uctx->aspace == (void *)0x77);
    CHECK(thread_info(child_user, &info) == OA_THREAD_OK);
    CHECK(info.tgid == 52);
    CHECK(info.detached == 0);

    CHECK(thread_clone(99, 53, g_kernel_stack, sizeof(g_kernel_stack), 0,
                       0) == OA_THREAD_EINVAL);
    CHECK(thread_clone(parent, 53, g_kernel_stack, 1024, 0, 0) ==
          OA_THREAD_EINVAL);
    CHECK(thread_clone(parent, 53, g_kernel_stack, sizeof(g_kernel_stack), 0,
                       (1u << 30)) == OA_THREAD_ENOTSUP);
    CHECK(thread_clone_user(parent, 53, 0, (1u << 30)) ==
          OA_THREAD_ENOTSUP);
    CHECK(thread_clone_user(99, 53, 0, 0) == OA_THREAD_EINVAL);
}

int main(void) {
    test_create_and_info();
    test_exit_join_detach();
    test_current_and_frame();
    test_clone();
    if (failures) {
        printf("thread: %d test(s) failed\n", failures);
        return 1;
    }
    printf("thread: all tests passed\n");
    return 0;
}
