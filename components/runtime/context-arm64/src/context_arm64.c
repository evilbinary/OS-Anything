/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Extended context.v1 provider for AArch64.
 *
 * A context is either:
 *   - ROOT/COOP: collaborative kernel execution stream ("saved_sp" frame);
 *   - TRAP: complete EL0/EL1 task frame (800 bytes) on its kernel stack,
 *     including x0-x30, ELR/SPSR, SP_EL0, Q0-Q31, FPCR/FPSR.
 *
 * context_activate() performs the task-side switch from exception/syscall
 * dispatch: it updates per-CPU current, marks context state and invokes the
 * registered address-space switch hook.  context_switch() remains the
 * collaborative switch for kernel-only contexts.
 */

#include "context.h"
#include "cpu.h"
#include "spinlock.h"
#include "string.h"

#define OA_CONTEXT_MAX 128
#define OA_CONTEXT_CPUS 8
#define OA_CONTEXT_COOP_FRAME_SIZE 240UL

enum {
    CTX_FREE = 0,
    CTX_READY = 1,
    CTX_RUNNING = 2,
};

enum {
    CTX_KIND_ROOT = 0,
    CTX_KIND_COOP = 1,
    CTX_KIND_TRAP = 2,
};

struct oa_context {
    unsigned long saved_sp; /* offset 0: used by switch.S */
    void *frame;            /* full trap frame for TRAP contexts */
    void *aspace;
    void *stack;
    unsigned long stack_size;
    unsigned long stack_peak;
    unsigned long tls;
    unsigned int flags;
    unsigned char kind;
    unsigned char state;
    unsigned char is_root;
    unsigned char reserved;
};

static struct oa_context g_pool[OA_CONTEXT_MAX];
static oa_context_t g_current[OA_CONTEXT_CPUS];
static oa_context_aspace_switch_t g_aspace_switch;
static spinlock_t g_pool_lock = SPINLOCK_INIT;
static int g_initialized;

extern void oa_context_switch_asm(oa_context_t from, oa_context_t to);
extern void oa_context_trampoline(void);

static unsigned int current_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_CONTEXT_CPUS ? id : 0;
}

static unsigned long pool_lock(void) {
    return spin_lock_irqsave(&g_pool_lock);
}

static void pool_unlock(unsigned long flags) {
    spin_unlock_irqrestore(&g_pool_lock, flags);
}

static int valid_slot(const struct oa_context *ctx) {
    return ctx >= &g_pool[0] && ctx < &g_pool[OA_CONTEXT_MAX];
}

static unsigned long align_down(unsigned long value, unsigned long align) {
    return value & ~(align - 1UL);
}

static int stack_valid(void *stack, unsigned long stack_size) {
    unsigned long base = (unsigned long)stack;
    if (!stack || stack_size < 4096 ||
        (base & 15UL) != 0 || base + stack_size < base) {
        return 0;
    }
    return 1;
}

static void *alloc_context_locked(int kind, unsigned int flags, void *aspace,
                                  void *stack, unsigned long stack_size) {
    for (int i = 1; i < OA_CONTEXT_MAX; i++) {
        struct oa_context *ctx = &g_pool[i];
        if (ctx->state != CTX_FREE) {
            continue;
        }
        memset(ctx, 0, sizeof(*ctx));
        ctx->kind = (unsigned char)kind;
        ctx->state = CTX_READY;
        ctx->flags = flags;
        ctx->aspace = aspace;
        ctx->stack = stack;
        ctx->stack_size = stack_size;
        return ctx;
    }
    return 0;
}

static void update_stack_peak(struct oa_context *ctx, unsigned long sp) {
    if (!ctx || !ctx->stack || ctx->stack_size == 0) {
        return;
    }
    unsigned long base = (unsigned long)ctx->stack;
    unsigned long top = base + ctx->stack_size;
    if (sp < base || sp > top) {
        return;
    }
    unsigned long used = top - sp;
    if (used > ctx->stack_size) {
        return;
    }
    if (used > ctx->stack_peak) {
        ctx->stack_peak = used;
    }
}

void *context_frame_alloc(void *stack, unsigned long stack_size) {
    if (!stack_valid(stack, stack_size) ||
        stack_size < OA_CONTEXT_FRAME_SIZE) {
        return 0;
    }
    unsigned long top = align_down((unsigned long)stack + stack_size, 16UL);
    return (void *)(top - OA_CONTEXT_FRAME_SIZE);
}

static void zero_frame(void *frame) {
    unsigned long *words = (unsigned long *)frame;
    for (int i = 0; i < OA_CONTEXT_FRAME_SIZE / 8; i++) {
        words[i] = 0;
    }
}

void context_frame_init_kernel(void *frame, oa_context_entry_t entry,
                               void *arg) {
    if (!frame || !entry) {
        return;
    }
    zero_frame(frame);
    unsigned long *words = (unsigned long *)frame;
    words[0] = (unsigned long)arg;    /* x0 */
    words[31] = (unsigned long)entry; /* ELR_EL1 */
    words[32] = 0x5UL;                /* EL1h, DAIF unmasked */
    words[33] = 0;                    /* SP_EL0 */
}

void context_frame_init_user(void *frame, oa_context_entry_t entry,
                             void *arg, void *user_stack_top) {
    if (!frame || !entry) {
        return;
    }
    zero_frame(frame);
    unsigned long *words = (unsigned long *)frame;
    words[0] = (unsigned long)arg;    /* x0 */
    words[31] = (unsigned long)entry; /* ELR_EL1 */
    words[32] = 0;                    /* EL0t, DAIF unmasked */
    words[33] = align_down((unsigned long)user_stack_top, 16UL);
}

int context_init(void) {
    if (g_initialized) {
        return OA_CONTEXT_EBUSY;
    }
    memset(g_pool, 0, sizeof(g_pool));
    for (unsigned int i = 0; i < OA_CONTEXT_CPUS; i++) {
        g_current[i] = 0;
    }
    struct oa_context *root = &g_pool[0];
    root->kind = CTX_KIND_ROOT;
    root->state = CTX_RUNNING;
    root->flags = OA_CONTEXT_FLAG_FPU;
    root->is_root = 1;
    g_current[0] = root;
    g_aspace_switch = 0;
    g_initialized = 1;
    return OA_CONTEXT_OK;
}

unsigned int context_capacity(void) {
    return OA_CONTEXT_MAX;
}

int context_create(oa_context_entry_t entry,
                   void *arg,
                   void *stack,
                   unsigned long stack_size,
                   unsigned int flags,
                   oa_context_t *out) {
    if (!g_initialized || !entry || !stack || !out) {
        return OA_CONTEXT_EINVAL;
    }
    if ((flags & ~(OA_CONTEXT_FLAG_FPU)) != 0) {
        return OA_CONTEXT_ENOTSUP;
    }
    if (!stack_valid(stack, stack_size)) {
        return OA_CONTEXT_EINVAL;
    }

    unsigned long lock = pool_lock();
    struct oa_context *ctx = alloc_context_locked(
        CTX_KIND_COOP, flags | OA_CONTEXT_FLAG_FPU, 0, stack, stack_size);
    if (!ctx) {
        pool_unlock(lock);
        return OA_CONTEXT_ENOSPC;
    }

    unsigned long top = align_down((unsigned long)stack + stack_size, 16UL);
    unsigned long *frame =
        (unsigned long *)(top - OA_CONTEXT_COOP_FRAME_SIZE);
    for (unsigned long i = 0; i < OA_CONTEXT_COOP_FRAME_SIZE / 8; i++) {
        frame[i] = 0;
    }
    /* Restore path: x19=entry, x20=arg, x29=0, x30=trampoline. */
    frame[0] = (unsigned long)entry;
    frame[1] = (unsigned long)arg;
    frame[10] = 0;
    frame[11] = (unsigned long)oa_context_trampoline;

    ctx->saved_sp = (unsigned long)frame;
    ctx->frame = 0;
    *out = ctx;
    pool_unlock(lock);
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
    if (!g_initialized || !entry || !user_stack_top || !kernel_stack || !out) {
        return OA_CONTEXT_EINVAL;
    }
    if ((flags & ~(OA_CONTEXT_FLAG_FPU | OA_CONTEXT_FLAG_USER |
                   OA_CONTEXT_FLAG_ASPACE | OA_CONTEXT_FLAG_KERNEL)) != 0) {
        return OA_CONTEXT_ENOTSUP;
    }
    if ((flags & OA_CONTEXT_FLAG_USER) &&
        (flags & OA_CONTEXT_FLAG_KERNEL)) {
        return OA_CONTEXT_EINVAL;
    }
    if (((unsigned long)user_stack_top & 15UL) != 0 ||
        !stack_valid(kernel_stack, kernel_stack_size) ||
        kernel_stack_size < OA_CONTEXT_FRAME_SIZE) {
        return OA_CONTEXT_EINVAL;
    }

    void *frame = context_frame_alloc(kernel_stack, kernel_stack_size);
    if (!frame) {
        return OA_CONTEXT_EINVAL;
    }

    unsigned long lock = pool_lock();
    unsigned int ctx_flags = flags | OA_CONTEXT_FLAG_FPU;
    if (!(ctx_flags & (OA_CONTEXT_FLAG_USER | OA_CONTEXT_FLAG_KERNEL))) {
        ctx_flags |= OA_CONTEXT_FLAG_USER;
    }
    if (aspace) {
        ctx_flags |= OA_CONTEXT_FLAG_ASPACE;
    }
    struct oa_context *ctx = alloc_context_locked(
        CTX_KIND_TRAP, ctx_flags, aspace, kernel_stack, kernel_stack_size);
    if (!ctx) {
        pool_unlock(lock);
        return OA_CONTEXT_ENOSPC;
    }
    if (flags & OA_CONTEXT_FLAG_KERNEL) {
        context_frame_init_kernel(frame, entry, arg);
    } else {
        context_frame_init_user(frame, entry, arg, user_stack_top);
    }
    ctx->frame = frame;
    ctx->stack_peak = OA_CONTEXT_FRAME_SIZE;
    *out = ctx;
    pool_unlock(lock);
    return OA_CONTEXT_OK;
}

int context_clone(oa_context_t parent,
                  void *kernel_stack,
                  unsigned long kernel_stack_size,
                  void *aspace,
                  oa_context_t *out) {
    if (!g_initialized || !parent || !out || !valid_slot(parent)) {
        return OA_CONTEXT_EINVAL;
    }
    if (parent->state == CTX_FREE || parent->kind != CTX_KIND_TRAP ||
        !parent->frame) {
        return OA_CONTEXT_EINVAL;
    }
    if (!stack_valid(kernel_stack, kernel_stack_size) ||
        kernel_stack_size < OA_CONTEXT_FRAME_SIZE) {
        return OA_CONTEXT_EINVAL;
    }
    void *frame = context_frame_alloc(kernel_stack, kernel_stack_size);
    if (!frame) {
        return OA_CONTEXT_EINVAL;
    }

    unsigned long lock = pool_lock();
    void *space = aspace ? aspace : parent->aspace;
    unsigned int flags = parent->flags;
    if (space) {
        flags |= OA_CONTEXT_FLAG_ASPACE;
    }
    struct oa_context *ctx = alloc_context_locked(
        CTX_KIND_TRAP, flags, space, kernel_stack, kernel_stack_size);
    if (!ctx) {
        pool_unlock(lock);
        return OA_CONTEXT_ENOSPC;
    }
    memcpy(frame, parent->frame, OA_CONTEXT_FRAME_SIZE);
    ((unsigned long *)frame)[0] = 0; /* child returns 0 from fork */
    ctx->frame = frame;
    ctx->tls = parent->tls;
    ctx->stack_peak = OA_CONTEXT_FRAME_SIZE;
    *out = ctx;
    pool_unlock(lock);
    return OA_CONTEXT_OK;
}

void context_switch(oa_context_t next) {
    if (!g_initialized || !next || !valid_slot(next)) {
        return;
    }
    unsigned int slot = current_slot();
    oa_context_t prev = g_current[slot];
    if (!prev || prev == next || next->state == CTX_FREE ||
        next->kind == CTX_KIND_TRAP) {
        return;
    }
    if (prev->kind == CTX_KIND_COOP || prev->kind == CTX_KIND_ROOT) {
        prev->state = CTX_READY;
    } else {
        return;
    }
    if (next->kind != CTX_KIND_COOP && next->kind != CTX_KIND_ROOT) {
        return;
    }
    next->state = CTX_RUNNING;
    g_current[slot] = next;
    oa_context_switch_asm(prev, next);
    /* The current context resumes here after a later switch back. */
    update_stack_peak(prev, prev->saved_sp);
}

static void context_arch_set_tls(unsigned long tls) {
#if defined(__aarch64__)
    __asm__ volatile("msr tpidr_el0, %0" :: "r"(tls) : "memory");
#else
    (void)tls;
#endif
}

void *context_activate(oa_context_t next) {
    if (!next) {
        context_deactivate();
        return 0;
    }
    if (!g_initialized || !valid_slot(next) ||
        next->state == CTX_FREE || next->kind != CTX_KIND_TRAP ||
        !next->frame) {
        return 0;
    }
    if (next->aspace && g_aspace_switch) {
        if (g_aspace_switch(next->aspace) != 0) {
            return 0;
        }
    }
    unsigned int slot = current_slot();
    oa_context_t prev = g_current[slot];
    if (prev && prev != next && prev->kind == CTX_KIND_TRAP) {
        prev->tls = cpu_get_tls();
        prev->state = CTX_READY;
    }
    next->state = CTX_RUNNING;
    g_current[slot] = next;
    context_arch_set_tls(next->tls);
    return next->frame;
}

void context_deactivate(void) {
    unsigned int slot = current_slot();
    oa_context_t prev = g_current[slot];
    if (prev && prev->kind == CTX_KIND_TRAP) {
        if (prev->state == CTX_RUNNING) {
            prev->tls = cpu_get_tls();
            prev->state = CTX_READY;
        }
        g_current[slot] = 0;
    }
}

oa_context_t context_current(void) {
    if (!g_initialized) {
        return 0;
    }
    return g_current[current_slot()];
}

int context_destroy(oa_context_t ctx) {
    if (!ctx || !valid_slot(ctx)) {
        return OA_CONTEXT_EINVAL;
    }
    unsigned long lock = pool_lock();
    if (ctx->is_root) {
        pool_unlock(lock);
        return OA_CONTEXT_EBUSY;
    }
    if (ctx->state == CTX_FREE) {
        pool_unlock(lock);
        return OA_CONTEXT_EINVAL;
    }
    for (unsigned int i = 0; i < OA_CONTEXT_CPUS; i++) {
        if (g_current[i] == ctx) {
            pool_unlock(lock);
            return OA_CONTEXT_EBUSY;
        }
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->state = CTX_FREE;
    pool_unlock(lock);
    return OA_CONTEXT_OK;
}

unsigned long context_caps(void) {
    return OA_CONTEXT_CAP_FPU | OA_CONTEXT_CAP_IRQ |
           OA_CONTEXT_CAP_ASPACE | OA_CONTEXT_CAP_SMP;
}

unsigned long context_stack_peak(oa_context_t ctx) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE) {
        return 0;
    }
    return ctx->stack_peak <= ctx->stack_size ? ctx->stack_peak
                                              : ctx->stack_size;
}

int context_bind_aspace(oa_context_t ctx, void *aspace) {
    if (!g_initialized || !ctx || !valid_slot(ctx) ||
        ctx->state == CTX_FREE) {
        return OA_CONTEXT_EINVAL;
    }
    unsigned long lock = pool_lock();
    ctx->aspace = aspace;
    if (aspace) {
        ctx->flags |= OA_CONTEXT_FLAG_ASPACE;
    } else {
        ctx->flags &= ~OA_CONTEXT_FLAG_ASPACE;
    }
    pool_unlock(lock);
    return OA_CONTEXT_OK;
}

void *context_aspace(oa_context_t ctx) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE) {
        return 0;
    }
    return ctx->aspace;
}

void context_set_aspace_switch(oa_context_aspace_switch_t fn) {
    g_aspace_switch = fn;
}

int context_bind_frame(oa_context_t ctx, void *frame) {
    if (!g_initialized || !ctx || !valid_slot(ctx) || !frame ||
        ctx->state == CTX_FREE || ctx->kind != CTX_KIND_TRAP) {
        return OA_CONTEXT_EINVAL;
    }
    unsigned long lock = pool_lock();
    ctx->frame = frame;
    update_stack_peak(ctx, (unsigned long)frame);
    pool_unlock(lock);
    return OA_CONTEXT_OK;
}

void *context_frame(oa_context_t ctx) {
    if (!g_initialized || !ctx || !valid_slot(ctx) ||
        ctx->state == CTX_FREE) {
        return 0;
    }
    return ctx->frame;
}

unsigned long context_frame_size(void) {
    return OA_CONTEXT_FRAME_SIZE;
}

static int context_reg_offset(unsigned int reg) {
    switch (reg) {
    case OA_CONTEXT_REG_ARG0:
    case OA_CONTEXT_REG_RETURN:
    case OA_CONTEXT_REG_SYSCALL_NR:
        return 0 * 8;
    case OA_CONTEXT_REG_ARG1:
    case OA_CONTEXT_REG_SYSCALL_ARG0:
        return 1 * 8;
    case OA_CONTEXT_REG_ARG2:
    case OA_CONTEXT_REG_SYSCALL_ARG1:
        return 2 * 8;
    case OA_CONTEXT_REG_ARG3:
    case OA_CONTEXT_REG_SYSCALL_ARG2:
        return 3 * 8;
    case OA_CONTEXT_REG_ARG4:
    case OA_CONTEXT_REG_SYSCALL_ARG3:
        return 4 * 8;
    case OA_CONTEXT_REG_ARG5:
    case OA_CONTEXT_REG_SYSCALL_ARG4:
        return 5 * 8;
    case OA_CONTEXT_REG_SYSCALL_ARG5:
        return 6 * 8;
    case OA_CONTEXT_REG_FP:
        return 29 * 8;
    case OA_CONTEXT_REG_LR:
        return 30 * 8;
    case OA_CONTEXT_REG_PC:
        return 31 * 8;
    case OA_CONTEXT_REG_PSR:
        return 32 * 8;
    case OA_CONTEXT_REG_SP:
        return 33 * 8;
    default:
        return -1;
    }
}

int context_frame_get(const void *frame, unsigned int reg,
                      unsigned long *value) {
    int offset = context_reg_offset(reg);
    if (!frame || !value || offset < 0) {
        return OA_CONTEXT_EINVAL;
    }
    *value = *(const unsigned long *)((const unsigned char *)frame + offset);
    return OA_CONTEXT_OK;
}

int context_frame_set(void *frame, unsigned int reg, unsigned long value) {
    int offset = context_reg_offset(reg);
    if (!frame || offset < 0) {
        return OA_CONTEXT_EINVAL;
    }
    *(unsigned long *)((unsigned char *)frame + offset) = value;
    return OA_CONTEXT_OK;
}

int context_get_reg(oa_context_t ctx, unsigned int reg,
                    unsigned long *value) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE || !ctx->frame) {
        return OA_CONTEXT_EINVAL;
    }
    return context_frame_get(ctx->frame, reg, value);
}

int context_set_reg(oa_context_t ctx, unsigned int reg, unsigned long value) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE || !ctx->frame) {
        return OA_CONTEXT_EINVAL;
    }
    return context_frame_set(ctx->frame, reg, value);
}

int context_set_tls(oa_context_t ctx, unsigned long tls) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE) {
        return OA_CONTEXT_EINVAL;
    }
    ctx->tls = tls;
    if (g_current[current_slot()] == ctx) {
        context_arch_set_tls(tls);
    }
    return OA_CONTEXT_OK;
}

unsigned long context_get_tls(oa_context_t ctx) {
    if (!ctx || !valid_slot(ctx) || ctx->state == CTX_FREE) {
        return 0UL;
    }
    return ctx->tls;
}
