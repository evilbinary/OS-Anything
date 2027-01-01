/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly task contexts.  All wasm processes share one linear memory
 * and one C stack: the scheduler runs a child process as a nested call from
 * the parent's blocking syscall and unwinds it with a wasm exception when it
 * exits.  Each context still keeps a portable 800-byte register frame, the
 * copied user arguments and its logical aspace, matching context-sim so the
 * reused process/posix-proc code works unchanged.
 */

#include "context.h"
#include "cpu.h"

#include <stdint.h>

#define SIM_CONTEXT_MAX 64
#define SIM_ARG_MAX 8
#define SIM_ARG_LEN 96

enum {
    CTX_FREE = 0,
    CTX_READY = 1,
    CTX_RUNNING = 2,
};

typedef struct oa_context {
    int used;
    int state;
    unsigned int flags;
    void *aspace;
    void *frame;
    unsigned long long frame_words[OA_CONTEXT_FRAME_SIZE / 8];
    unsigned long tls;
    oa_context_entry_t entry;
    void *arg;
    int user_mode;
    int started;
    int argc;
    char **argv;
    char **envp;
    char arg_storage[SIM_ARG_MAX * SIM_ARG_LEN * 2];
    char *argv_ptrs[SIM_ARG_MAX + 1];
    char *envp_ptrs[SIM_ARG_MAX + 1];
    unsigned long stack_peak;
} sim_context_t;

static sim_context_t g_pool[SIM_CONTEXT_MAX];
static oa_context_t g_current_ctx;
static int g_initialized;
static oa_context_aspace_switch_t g_aspace_switch;
static unsigned long g_handoff_result;
static int g_handoff_result_valid;

extern int oa_wasm_call_protected(void *entry, int argc, char **argv,
                                  char **envp);

static int valid_slot(const sim_context_t *ctx) {
    if (!ctx) {
        return 0;
    }
    unsigned long index = (unsigned long)(ctx - g_pool);
    return index < SIM_CONTEXT_MAX;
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

static unsigned long read_frame_word(const void *frame, unsigned int reg) {
    int offset = context_reg_offset(reg);
    if (!frame || offset < 0) {
        return 0;
    }
    const unsigned char *src = (const unsigned char *)frame + offset;
    unsigned long long raw = 0;
    for (int i = 0; i < 8; i++) {
        raw |= (unsigned long long)src[i] << (i * 8);
    }
    return (unsigned long)raw;
}

static void write_frame_word(void *frame, unsigned int reg,
                             unsigned long value) {
    int offset = context_reg_offset(reg);
    if (!frame || offset < 0) {
        return;
    }
    unsigned char *dst = (unsigned char *)frame + offset;
    unsigned long long raw = (unsigned long long)value;
    for (int i = 0; i < 8; i++) {
        dst[i] = (unsigned char)((raw >> (i * 8)) & 0xffULL);
    }
}

static void zero_frame(void *frame) {
    unsigned char *p = (unsigned char *)frame;
    for (unsigned long i = 0; i < OA_CONTEXT_FRAME_SIZE; i++) {
        p[i] = 0;
    }
}

void *context_frame_alloc(void *stack, unsigned long stack_size) {
    if (!stack || stack_size < OA_CONTEXT_FRAME_SIZE) {
        return 0;
    }
    unsigned long top = ((unsigned long)(uintptr_t)stack + stack_size) & ~15UL;
    return (void *)(uintptr_t)(top - OA_CONTEXT_FRAME_SIZE);
}

void context_frame_init_kernel(void *frame, oa_context_entry_t entry,
                               void *arg) {
    if (!frame || !entry) {
        return;
    }
    zero_frame(frame);
    write_frame_word(frame, OA_CONTEXT_REG_ARG0,
                     (unsigned long)(uintptr_t)arg);
    write_frame_word(frame, OA_CONTEXT_REG_PC,
                     (unsigned long)(uintptr_t)entry);
    write_frame_word(frame, OA_CONTEXT_REG_PSR, 0x5UL);
}

void context_frame_init_user(void *frame, oa_context_entry_t entry,
                             void *arg, void *user_stack_top) {
    if (!frame || !entry) {
        return;
    }
    zero_frame(frame);
    write_frame_word(frame, OA_CONTEXT_REG_ARG0,
                     (unsigned long)(uintptr_t)arg);
    write_frame_word(frame, OA_CONTEXT_REG_PC,
                     (unsigned long)(uintptr_t)entry);
    write_frame_word(frame, OA_CONTEXT_REG_PSR, 0);
    write_frame_word(frame, OA_CONTEXT_REG_SP,
                     (unsigned long)(uintptr_t)user_stack_top & ~15UL);
}

static int copy_user_string(char *dst, unsigned long cap, const char *src) {
    if (!dst || cap == 0 || !src) {
        return -22;
    }
    for (unsigned long i = 0; i + 1 < cap; i++) {
        char c = src[i];
        dst[i] = c;
        if (c == 0) {
            return 0;
        }
    }
    dst[cap - 1] = 0;
    return -36;
}

static void copy_args_from_stack(sim_context_t *ctx, unsigned long argc,
                                 unsigned long argv_va,
                                 unsigned long envp_va) {
    unsigned long count = argc;
    if (count > SIM_ARG_MAX) {
        count = SIM_ARG_MAX;
    }
    ctx->argc = (int)count;
    unsigned long storage_pos = 0;
    char *storage = ctx->arg_storage;
    const unsigned long *argv_ptr =
        (const unsigned long *)(uintptr_t)argv_va;
    for (unsigned long i = 0; i < count; i++) {
        ctx->argv_ptrs[i] = storage + storage_pos;
        if (argv_ptr) {
            unsigned long str_va = argv_ptr[i];
            if (str_va) {
                copy_user_string(storage + storage_pos, SIM_ARG_LEN,
                                 (const char *)(uintptr_t)str_va);
            } else {
                storage[storage_pos] = 0;
            }
        } else {
            storage[storage_pos] = 0;
        }
        storage_pos += SIM_ARG_LEN;
    }
    ctx->argv_ptrs[count] = 0;
    unsigned long envc = 0;
    const unsigned long *envp_ptr =
        (const unsigned long *)(uintptr_t)envp_va;
    while (envp_ptr && envc < SIM_ARG_MAX) {
        unsigned long str_va = envp_ptr[envc];
        if (!str_va) {
            break;
        }
        ctx->envp_ptrs[envc] = storage + storage_pos;
        copy_user_string(storage + storage_pos, SIM_ARG_LEN,
                         (const char *)(uintptr_t)str_va);
        storage_pos += SIM_ARG_LEN;
        envc++;
    }
    ctx->envp_ptrs[envc] = 0;
    ctx->argv = ctx->argv_ptrs;
    ctx->envp = ctx->envp_ptrs;
}

static void copy_args_from_frame(sim_context_t *ctx) {
    unsigned long argc = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG0);
    unsigned long argv = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG1);
    unsigned long envp = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG2);
    copy_args_from_stack(ctx, argc, argv, envp);
}

static void zero_bytes(void *dst, unsigned long n) {
    unsigned char *p = (unsigned char *)dst;
    for (unsigned long i = 0; i < n; i++) {
        p[i] = 0;
    }
}

static sim_context_t *alloc_context(unsigned int flags, void *aspace) {
    for (int i = 0; i < SIM_CONTEXT_MAX; i++) {
        sim_context_t *ctx = &g_pool[i];
        if (ctx->used) {
            continue;
        }
        zero_bytes(ctx, sizeof(*ctx));
        ctx->used = 1;
        ctx->state = CTX_READY;
        ctx->flags = flags;
        ctx->aspace = aspace;
        ctx->frame = ctx->frame_words;
        ctx->argc = 0;
        ctx->argv = ctx->argv_ptrs;
        ctx->envp = ctx->envp_ptrs;
        ctx->argv_ptrs[0] = 0;
        ctx->envp_ptrs[0] = 0;
        return ctx;
    }
    return 0;
}

int context_init(void) {
    if (g_initialized) {
        return OA_CONTEXT_EBUSY;
    }
    zero_bytes(g_pool, sizeof(g_pool));
    g_current_ctx = 0;
    g_aspace_switch = 0;
    g_initialized = 1;
    return OA_CONTEXT_OK;
}

unsigned int context_capacity(void) {
    return SIM_CONTEXT_MAX;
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
    if (stack_size < 4096) {
        return OA_CONTEXT_EINVAL;
    }
    sim_context_t *ctx = alloc_context(flags, 0);
    if (!ctx) {
        return OA_CONTEXT_ENOSPC;
    }
    ctx->entry = entry;
    ctx->arg = arg;
    ctx->user_mode = 0;
    write_frame_word(ctx->frame, OA_CONTEXT_REG_ARG0,
                     (unsigned long)(uintptr_t)arg);
    write_frame_word(ctx->frame, OA_CONTEXT_REG_PC,
                     (unsigned long)(uintptr_t)entry);
    *out = ctx;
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
    if (!g_initialized || !entry || !user_stack_top || !kernel_stack ||
        !out || kernel_stack_size < 64) {
        return OA_CONTEXT_EINVAL;
    }
    unsigned int kind_flags = flags;
    if (!(kind_flags & (OA_CONTEXT_FLAG_USER | OA_CONTEXT_FLAG_KERNEL))) {
        kind_flags |= OA_CONTEXT_FLAG_USER;
    }
    sim_context_t *ctx = alloc_context(kind_flags, aspace);
    if (!ctx) {
        return OA_CONTEXT_ENOSPC;
    }
    ctx->entry = entry;
    ctx->arg = arg;
    ctx->user_mode = (kind_flags & OA_CONTEXT_FLAG_USER) != 0;
    if (ctx->user_mode) {
        context_frame_init_user(ctx->frame, entry, arg, user_stack_top);
    } else {
        context_frame_init_kernel(ctx->frame, entry, arg);
    }
    ctx->stack_peak = OA_CONTEXT_FRAME_SIZE;
    *out = ctx;
    return OA_CONTEXT_OK;
}

int context_clone(oa_context_t parent_arg,
                  void *kernel_stack,
                  unsigned long kernel_stack_size,
                  void *aspace,
                  oa_context_t *out) {
    (void)parent_arg;
    (void)kernel_stack;
    (void)kernel_stack_size;
    (void)aspace;
    (void)out;
    /* Fork needs a second wasm stack snapshot; the wasm port runs the
     * sequential shell/spawn workload and reports ENOTSUP honestly. */
    return OA_CONTEXT_ENOTSUP;
}

void context_switch(oa_context_t next) {
    (void)next;
}

void *context_activate(oa_context_t next) {
    if (!g_initialized || !next || !valid_slot(next) ||
        next->state == CTX_FREE) {
        return 0;
    }
    sim_context_t *ctx = (sim_context_t *)next;
    if (ctx->aspace && g_aspace_switch) {
        if (g_aspace_switch(ctx->aspace) != 0) {
            return 0;
        }
    }
    oa_context_t prev = g_current_ctx;
    if (prev && prev != next) {
        sim_context_t *prev_ctx = (sim_context_t *)prev;
        if (prev_ctx->state == CTX_RUNNING) {
            prev_ctx->state = CTX_READY;
        }
    }
    ctx->state = CTX_RUNNING;
    g_current_ctx = next;
    return ctx->frame;
}

void context_deactivate(void) {
    if (!g_initialized) {
        return;
    }
    oa_context_t prev = g_current_ctx;
    if (prev) {
        sim_context_t *prev_ctx = (sim_context_t *)prev;
        if (prev_ctx->state == CTX_RUNNING) {
            prev_ctx->state = CTX_READY;
        }
    }
    g_current_ctx = 0;
}

oa_context_t context_current(void) {
    if (!g_initialized) {
        return 0;
    }
    return g_current_ctx;
}

int context_destroy(oa_context_t ctx_arg) {
    if (!ctx_arg || !valid_slot(ctx_arg)) {
        return OA_CONTEXT_EINVAL;
    }
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx->used) {
        return OA_CONTEXT_EINVAL;
    }
    if (g_current_ctx == ctx_arg) {
        return OA_CONTEXT_EBUSY;
    }
    zero_bytes(ctx, sizeof(*ctx));
    ctx->state = CTX_FREE;
    return OA_CONTEXT_OK;
}

unsigned long context_caps(void) {
    return OA_CONTEXT_CAP_FPU | OA_CONTEXT_CAP_IRQ |
           OA_CONTEXT_CAP_ASPACE | OA_CONTEXT_CAP_SMP;
}

unsigned long context_stack_peak(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used) {
        return 0;
    }
    return ctx->stack_peak;
}

int context_bind_aspace(oa_context_t ctx_arg, void *aspace) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used) {
        return OA_CONTEXT_EINVAL;
    }
    ctx->aspace = aspace;
    if (aspace) {
        ctx->flags |= OA_CONTEXT_FLAG_ASPACE;
    } else {
        ctx->flags &= ~OA_CONTEXT_FLAG_ASPACE;
    }
    return OA_CONTEXT_OK;
}

void *context_aspace(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->aspace : 0;
}

void context_set_aspace_switch(oa_context_aspace_switch_t fn) {
    g_aspace_switch = fn;
}

int context_bind_frame(oa_context_t ctx_arg, void *frame) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used || !frame) {
        return OA_CONTEXT_EINVAL;
    }
    ctx->frame = frame;
    return OA_CONTEXT_OK;
}

void *context_frame(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->frame : 0;
}

unsigned long context_frame_size(void) {
    return OA_CONTEXT_FRAME_SIZE;
}

int context_frame_get(const void *frame, unsigned int reg,
                      unsigned long *value) {
    if (!frame || !value || context_reg_offset(reg) < 0) {
        return OA_CONTEXT_EINVAL;
    }
    *value = read_frame_word(frame, reg);
    return OA_CONTEXT_OK;
}

int context_frame_set(void *frame, unsigned int reg, unsigned long value) {
    if (!frame || context_reg_offset(reg) < 0) {
        return OA_CONTEXT_EINVAL;
    }
    write_frame_word(frame, reg, value);
    return OA_CONTEXT_OK;
}

int context_get_reg(oa_context_t ctx_arg, unsigned int reg,
                    unsigned long *value) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used || !ctx->frame) {
        return OA_CONTEXT_EINVAL;
    }
    return context_frame_get(ctx->frame, reg, value);
}

int context_set_reg(oa_context_t ctx_arg, unsigned int reg,
                    unsigned long value) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used || !ctx->frame) {
        return OA_CONTEXT_EINVAL;
    }
    int rc = context_frame_set(ctx->frame, reg, value);
    if (rc == OA_CONTEXT_OK && reg == OA_CONTEXT_REG_ARG2 &&
        ctx->user_mode && !ctx->started) {
        unsigned long argc = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG0);
        unsigned long argv = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG1);
        unsigned long envp = value;
        copy_args_from_stack(ctx, argc, argv, envp);
    }
    return rc;
}

int context_set_tls(oa_context_t ctx_arg, unsigned long tls) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used) {
        return OA_CONTEXT_EINVAL;
    }
    ctx->tls = tls;
    return OA_CONTEXT_OK;
}

unsigned long context_get_tls(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->tls : 0;
}

int context_wasm_is_user(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used && ctx->user_mode;
}

int context_wasm_user_mode(oa_context_t ctx_arg) {
    return context_wasm_is_user(ctx_arg);
}

void context_wasm_mark_started(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (ctx && ctx->used) {
        ctx->started = 1;
    }
}

void context_wasm_prepare_exec(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (ctx && ctx->used) {
        ctx->started = 0;
        copy_args_from_frame(ctx);
    }
}

unsigned long context_wasm_pc(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || !ctx->used || !ctx->frame) {
        return 0;
    }
    return read_frame_word(ctx->frame, OA_CONTEXT_REG_PC);
}

int context_wasm_argc(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->argc : 0;
}

char **context_wasm_argv(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->argv : 0;
}

char **context_wasm_envp(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->used ? ctx->envp : 0;
}

void context_wasm_run(void) {
    for (;;) {
        oa_context_t ctx = context_current();
        if (!ctx || !context_wasm_is_user(ctx)) {
            return;
        }
        context_wasm_mark_started(ctx);
        unsigned long pc = context_wasm_pc(ctx);
        int argc = context_wasm_argc(ctx);
        char **argv = context_wasm_argv(ctx);
        char **envp = context_wasm_envp(ctx);
        int reason = oa_wasm_call_protected((void *)(unsigned long)pc, argc,
                                            argv, envp);
        if (reason == 1) {
            /* exec: frame PC/args were replaced by posix_proc_exec_elf. */
            context_wasm_prepare_exec(ctx);
            continue;
        }
        return;
    }
}

void context_wasm_note_handoff_result(unsigned long value) {
    g_handoff_result = value;
    g_handoff_result_valid = 1;
}

int context_wasm_take_handoff_result(unsigned long *out) {
    if (!g_handoff_result_valid) {
        return 0;
    }
    if (out) {
        *out = g_handoff_result;
    }
    g_handoff_result_valid = 0;
    return 1;
}
