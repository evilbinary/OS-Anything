/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host-simulated task context and cooperative thread scheduler.
 *
 * Every simulated process owns one host thread.  User code runs only while
 * its context holds the global scheduler token; blocked syscalls park the
 * host thread and hand the token to the next context selected by the reused
 * process/posix code.  Register state is kept in a portable 800-byte frame
 * storing the arch-neutral register roles consumed by posix-proc/signal.
 */

#include "context.h"
#include "cpu.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <sys/mman.h>
#endif

#ifndef MAP_ANONYMOUS
#ifdef MAP_ANON
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif

#define SIM_CONTEXT_MAX 64
#define SIM_CPUS 4
#define SIM_ARG_MAX 8
#define SIM_ARG_LEN 96
#define SIM_CTX_STACK_SIZE 0x200000UL
#define SIM_WIN_STACK_BASE 0x54000000UL
#define SIM_POSIX_STACK_BASE 0x54000000UL
#define SIM_ELF_SNAP_SIZE 0x400000UL
#define SIM_MMAP_SNAP_BASE 0x48600000UL
#define SIM_MMAP_SNAP_SIZE 0x200000UL
#define SIM_ELF_SLOT_MASK ~0x3FFFFFUL

typedef struct sim_mem_group {
    int used;
    int members;
    struct oa_context *resident;
    unsigned long elf_base;
    unsigned long elf_size;
} sim_mem_group_t;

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

typedef struct oa_context {
    int used;
    int kind;
    int state;
    unsigned int flags;
    int is_root;
    void *aspace;
    void *frame;
    unsigned long frame_words[OA_CONTEXT_FRAME_SIZE / sizeof(unsigned long)];
    unsigned long tls;
    oa_context_entry_t entry;
    void *arg;
    int user_mode;
    int argc;
    char **argv;
    char **envp;
    char arg_storage[SIM_ARG_MAX * SIM_ARG_LEN * 2];
    char *argv_ptrs[SIM_ARG_MAX + 1];
    char *envp_ptrs[SIM_ARG_MAX + 1];
    unsigned long stack_peak;
    int assigned_cpu;

#ifdef _WIN32
    HANDLE thread;
    CONDITION_VARIABLE cv;
#else
    pthread_t thread;
    pthread_cond_t cv;
#endif
    void *low_stack;
    int cond_ready;
    int thread_started;
    int thread_done;
    int syscall_valid;
    sim_syscall_regs_t syscall_regs;
    int resume_valid;
    sim_syscall_regs_t resume_regs;
    sim_mem_group_t *mem_group;
    unsigned char *shadow_elf;
    unsigned char *shadow_mmap;
} sim_context_t;

static sim_context_t g_pool[SIM_CONTEXT_MAX];
static sim_mem_group_t g_mem_groups[SIM_CONTEXT_MAX];
static void *g_stack_map[SIM_CONTEXT_MAX];
static oa_context_t g_current_ctx[SIM_CPUS];
static oa_context_t g_cpu_active[SIM_CPUS];
static int g_initialized;
static int g_active_threads;
static oa_context_aspace_switch_t g_aspace_switch;
static __thread oa_context_t tls_self;

#ifdef _WIN32
static CRITICAL_SECTION g_mu;
static int g_mu_ready;
static CONDITION_VARIABLE g_cpu_cv[SIM_CPUS];
#else
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cpu_cv[SIM_CPUS];
#endif

extern void sim_win_call_on_stack(void *stack_top, void (*fn)(void *),
                                  void *arg) __attribute__((noreturn));
extern void sim_user_resume(const sim_syscall_regs_t *regs)
    __attribute__((noreturn));

static void sim_lock(void) {
#ifdef _WIN32
    if (!g_mu_ready) {
        InitializeCriticalSection(&g_mu);
        g_mu_ready = 1;
    }
    EnterCriticalSection(&g_mu);
#else
    pthread_mutex_lock(&g_mu);
#endif
}

static void sim_unlock(void) {
#ifdef _WIN32
    LeaveCriticalSection(&g_mu);
#else
    pthread_mutex_unlock(&g_mu);
#endif
}

static void sim_cond_init(sim_context_t *ctx) {
    if (ctx->cond_ready) {
        return;
    }
#ifdef _WIN32
    InitializeConditionVariable(&ctx->cv);
#else
    pthread_cond_init(&ctx->cv, 0);
#endif
    ctx->cond_ready = 1;
}

static void sim_cond_wait(sim_context_t *ctx) {
#ifdef _WIN32
    SleepConditionVariableCS(&ctx->cv, &g_mu, INFINITE);
#else
    pthread_cond_wait(&ctx->cv, &g_mu);
#endif
}

static void sim_cond_signal(sim_context_t *ctx) {
    if (!ctx || !ctx->cond_ready) {
        return;
    }
#ifdef _WIN32
    WakeConditionVariable(&ctx->cv);
#else
    pthread_cond_signal(&ctx->cv);
#endif
}

static void sim_cpu_cv_init_all(void) {
    for (int i = 0; i < SIM_CPUS; i++) {
#ifdef _WIN32
        InitializeConditionVariable(&g_cpu_cv[i]);
#else
        pthread_cond_init(&g_cpu_cv[i], 0);
#endif
    }
}

static void sim_cpu_cv_wait(int cpu) {
#ifdef _WIN32
    SleepConditionVariableCS(&g_cpu_cv[cpu], &g_mu, INFINITE);
#else
    pthread_cond_wait(&g_cpu_cv[cpu], &g_mu);
#endif
}

static void sim_cpu_cv_signal(int cpu) {
    if (cpu < 0 || cpu >= SIM_CPUS) {
        return;
    }
#ifdef _WIN32
    WakeConditionVariable(&g_cpu_cv[cpu]);
#else
    pthread_cond_signal(&g_cpu_cv[cpu]);
#endif
}

static int ctx_is_active(oa_context_t ctx) {
    for (int i = 0; i < SIM_CPUS; i++) {
        if (g_cpu_active[i] == ctx) {
            return 1;
        }
    }
    return 0;
}

static void sim_thread_sleep_forever(void) {
#ifdef _WIN32
    Sleep(INFINITE);
#else
    for (;;) {
        pause();
    }
#endif
}

static void sim_thread_exit(void) __attribute__((noreturn));
static void sim_thread_exit(void) {
#ifdef _WIN32
    ExitThread(0);
#else
    pthread_exit(0);
#endif
}

static void context_sim_thread_entry(sim_context_t *ctx);

static void sim_thread_body(sim_context_t *ctx) {
#ifdef _WIN32
    if (ctx->low_stack && !ctx->resume_valid) {
        void *top = (unsigned char *)ctx->low_stack + SIM_CTX_STACK_SIZE - 0x1000;
        sim_win_call_on_stack(top, (void (*)(void *))context_sim_thread_entry,
                              ctx);
    }
#endif
    context_sim_thread_entry(ctx);
}

#ifdef _WIN32
static DWORD WINAPI sim_thread_proc(LPVOID arg) {
    sim_thread_body((sim_context_t *)arg);
    return 0;
}
#else
static void *sim_thread_proc(void *arg) {
    sim_thread_body((sim_context_t *)arg);
    return 0;
}
#endif

static void *low_stack_for_slot(unsigned long slot) {
    if (slot >= SIM_CONTEXT_MAX) {
        return 0;
    }
    if (g_stack_map[slot]) {
        return g_stack_map[slot];
    }
#ifdef _WIN32
    void *stack = VirtualAlloc(
        (void *)(SIM_WIN_STACK_BASE + slot * SIM_CTX_STACK_SIZE),
        SIM_CTX_STACK_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *stack = mmap(
        (void *)(unsigned long)(SIM_POSIX_STACK_BASE +
                                slot * SIM_CTX_STACK_SIZE),
        SIM_CTX_STACK_SIZE, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (stack == MAP_FAILED) {
        stack = 0;
    }
#endif
    if (stack) {
        g_stack_map[slot] = stack;
    }
    return stack;
}

static int ensure_thread(sim_context_t *ctx) {
    if (ctx->thread_started) {
        return 0;
    }
    sim_cond_init(ctx);
    unsigned long slot = (unsigned long)(ctx - g_pool);
    ctx->low_stack = low_stack_for_slot(slot);
    if (!ctx->low_stack) {
        return -12;
    }
#ifdef _WIN32
    ctx->thread = CreateThread(NULL, 0, sim_thread_proc, ctx, 0, NULL);
    if (!ctx->thread) {
        return -12;
    }
    CloseHandle(ctx->thread);
    ctx->thread = 0;
#else
    void *stack = ctx->low_stack;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (!ctx->resume_valid) {
        pthread_attr_setstack(&attr, stack, SIM_CTX_STACK_SIZE);
    }
    if (pthread_create(&ctx->thread, &attr, sim_thread_proc, ctx) != 0) {
        pthread_attr_destroy(&attr);
        if (!ctx->resume_valid) {
            if (g_stack_map[slot] == stack) {
                g_stack_map[slot] = 0;
            }
            munmap(stack, SIM_CTX_STACK_SIZE);
            ctx->low_stack = 0;
        }
        return -12;
    }
    pthread_attr_destroy(&attr);
#endif
    ctx->thread_started = 1;
    sim_lock();
    g_active_threads++;
    sim_unlock();
    return 0;
}

static int valid_slot(const sim_context_t *ctx) {
    if (!ctx) {
        return 0;
    }
    unsigned long index = (unsigned long)(ctx - g_pool);
    return index < SIM_CONTEXT_MAX;
}

static void zero_frame(void *frame) {
    unsigned char *p = (unsigned char *)frame;
    for (unsigned long i = 0; i < OA_CONTEXT_FRAME_SIZE; i++) {
        p[i] = 0;
    }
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
    unsigned long value = 0;
    const unsigned char *src = (const unsigned char *)frame + offset;
    /* Frames use 64-bit register slots on every host. */
    unsigned long long raw = 0;
    for (int i = 0; i < 8; i++) {
        raw |= (unsigned long long)src[i] << (i * 8);
    }
    value = (unsigned long)raw;
    return value;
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

static sim_context_t *alloc_context(int kind, unsigned int flags,
                                    void *aspace) {
    for (int i = 0; i < SIM_CONTEXT_MAX; i++) {
        sim_context_t *ctx = &g_pool[i];
        if (ctx->used) {
            continue;
        }
        memset(ctx, 0, sizeof(*ctx));
        ctx->used = 1;
        ctx->kind = kind;
        ctx->state = CTX_READY;
        ctx->flags = flags;
        ctx->aspace = aspace;
        ctx->frame = ctx->frame_words;
        ctx->assigned_cpu = -1;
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
    sim_lock();
    if (g_initialized) {
        sim_unlock();
        return OA_CONTEXT_EBUSY;
    }
    memset(g_pool, 0, sizeof(g_pool));
    for (int i = 0; i < SIM_CPUS; i++) {
        g_current_ctx[i] = 0;
        g_cpu_active[i] = 0;
    }
    g_active_threads = 0;
    g_aspace_switch = 0;
    memset(g_mem_groups, 0, sizeof(g_mem_groups));
#ifdef _WIN32
    if (!g_mu_ready) {
        InitializeCriticalSection(&g_mu);
        g_mu_ready = 1;
    }
#endif
    sim_cpu_cv_init_all();
    g_initialized = 1;
    sim_unlock();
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
    sim_lock();
    sim_context_t *ctx = alloc_context(CTX_KIND_COOP, flags, 0);
    sim_unlock();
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
    sim_lock();
    sim_context_t *ctx =
        alloc_context(CTX_KIND_TRAP, kind_flags, aspace);
    sim_unlock();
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

static int mem_alloc_shadows_locked(sim_context_t *ctx) {
    if (!ctx->shadow_elf) {
        ctx->shadow_elf = (unsigned char *)malloc(SIM_ELF_SNAP_SIZE);
    }
    if (!ctx->shadow_mmap) {
        ctx->shadow_mmap = (unsigned char *)malloc(SIM_MMAP_SNAP_SIZE);
    }
    return (ctx->shadow_elf && ctx->shadow_mmap) ? 0 : -12;
}

static void mem_detach_locked(sim_context_t *ctx) {
    if (!ctx) {
        return;
    }
    free(ctx->shadow_elf);
    free(ctx->shadow_mmap);
    ctx->shadow_elf = 0;
    ctx->shadow_mmap = 0;
    sim_mem_group_t *g = ctx->mem_group;
    ctx->mem_group = 0;
    if (!g) {
        return;
    }
    if ((sim_context_t *)g->resident == ctx) {
        g->resident = 0;
    }
    if (g->members > 0) {
        g->members--;
    }
    if (g->members == 0) {
        memset(g, 0, sizeof(*g));
    }
}

static sim_mem_group_t *mem_group_get_locked(unsigned long elf_base) {
    sim_mem_group_t *free_slot = 0;
    for (int i = 0; i < SIM_CONTEXT_MAX; i++) {
        if (g_mem_groups[i].used) {
            if (g_mem_groups[i].elf_base == elf_base) {
                return &g_mem_groups[i];
            }
            continue;
        }
        if (!free_slot) {
            free_slot = &g_mem_groups[i];
        }
    }
    if (!free_slot) {
        return 0;
    }
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->used = 1;
    free_slot->elf_base = elf_base;
    free_slot->elf_size = SIM_ELF_SNAP_SIZE;
    return free_slot;
}

static void mem_swap_in_locked(sim_context_t *ctx) {
    if (!ctx || !ctx->mem_group) {
        return;
    }
    sim_mem_group_t *g = ctx->mem_group;
    if (g->resident == (struct oa_context *)ctx) {
        return;
    }
    sim_context_t *old = (sim_context_t *)g->resident;
    if (old && old->shadow_elf && old->shadow_mmap) {
        memcpy(old->shadow_elf, (const void *)(uintptr_t)g->elf_base,
               g->elf_size);
        memcpy(old->shadow_mmap, (const void *)(uintptr_t)SIM_MMAP_SNAP_BASE,
               SIM_MMAP_SNAP_SIZE);
    }
    if (ctx->shadow_elf && ctx->shadow_mmap) {
        memcpy((void *)(uintptr_t)g->elf_base, ctx->shadow_elf, g->elf_size);
        memcpy((void *)(uintptr_t)SIM_MMAP_SNAP_BASE, ctx->shadow_mmap,
               SIM_MMAP_SNAP_SIZE);
    }
    g->resident = (struct oa_context *)ctx;
}

static unsigned long long relocate_stack_value(unsigned long long value,
                                               unsigned long old_lo,
                                               unsigned long old_hi,
                                               unsigned long delta) {
    if (value >= (unsigned long long)old_lo &&
        value < (unsigned long long)old_hi) {
        return value + (unsigned long long)delta;
    }
    return value;
}

static void relocate_stack_words(unsigned long dst, unsigned long len,
                                 unsigned long old_lo, unsigned long old_hi,
                                 unsigned long delta) {
    for (unsigned long off = 0; off + 8 <= len; off += 8) {
        unsigned long long *slot =
            (unsigned long long *)(uintptr_t)(dst + off);
        *slot = relocate_stack_value(*slot, old_lo, old_hi, delta);
    }
}

static void clone_arg_ptrs(sim_context_t *dst, const sim_context_t *src) {
    memcpy(dst->arg_storage, src->arg_storage, sizeof(dst->arg_storage));
    uintptr_t src_lo = (uintptr_t)&src->arg_storage[0];
    uintptr_t src_hi = (uintptr_t)&src->arg_storage[sizeof(src->arg_storage)];
    for (int i = 0; i <= SIM_ARG_MAX; i++) {
        uintptr_t v = (uintptr_t)src->argv_ptrs[i];
        if (v >= src_lo && v < src_hi) {
            dst->argv_ptrs[i] =
                (char *)((uintptr_t)&dst->arg_storage[0] + (v - src_lo));
        } else {
            dst->argv_ptrs[i] = 0;
        }
        v = (uintptr_t)src->envp_ptrs[i];
        if (v >= src_lo && v < src_hi) {
            dst->envp_ptrs[i] =
                (char *)((uintptr_t)&dst->arg_storage[0] + (v - src_lo));
        } else {
            dst->envp_ptrs[i] = 0;
        }
    }
    dst->argv = dst->argv_ptrs;
    dst->envp = dst->envp_ptrs;
}

void context_sim_note_syscall(const void *raw_regs) {
    if (!raw_regs) {
        return;
    }
    sim_context_t *ctx = (sim_context_t *)tls_self;
    if (!ctx || !ctx->used) {
        ctx = (sim_context_t *)context_current();
    }
    if (!ctx || !ctx->used) {
        return;
    }
    memcpy(&ctx->syscall_regs, raw_regs, sizeof(ctx->syscall_regs));
    ctx->syscall_valid = 1;
}

void context_sim_clear_syscall(void) {
    sim_context_t *ctx = (sim_context_t *)tls_self;
    if (!ctx || !ctx->used) {
        ctx = (sim_context_t *)context_current();
    }
    if (ctx && ctx->used) {
        ctx->syscall_valid = 0;
    }
}

int context_clone(oa_context_t parent_arg,
                  void *kernel_stack,
                  unsigned long kernel_stack_size,
                  void *aspace,
                  oa_context_t *out) {
    (void)kernel_stack;
    (void)kernel_stack_size;
    if (!g_initialized || !parent_arg || !valid_slot(parent_arg) ||
        !aspace || !out) {
        return OA_CONTEXT_EINVAL;
    }
    sim_context_t *parent = (sim_context_t *)parent_arg;
    if (!parent->used || !parent->user_mode || !parent->syscall_valid) {
        return OA_CONTEXT_ENOTSUP;
    }
    sim_lock();
    sim_context_t *child =
        alloc_context(CTX_KIND_TRAP, parent->flags, aspace);
    if (!child) {
        sim_unlock();
        return OA_CONTEXT_ENOSPC;
    }
    unsigned long slot = (unsigned long)(child - g_pool);
    void *stack = low_stack_for_slot(slot);
    if (!stack) {
        memset(child, 0, sizeof(*child));
        child->state = CTX_FREE;
        sim_unlock();
        return -12;
    }
    child->low_stack = stack;
    child->entry = parent->entry;
    child->arg = parent->arg;
    child->user_mode = parent->user_mode;
    memcpy(child->frame_words, parent->frame_words, sizeof(child->frame_words));
    child->frame = child->frame_words;
    child->tls = parent->tls;
    child->stack_peak = parent->stack_peak;
    child->argc = parent->argc;
    clone_arg_ptrs(child, parent);

    sim_syscall_regs_t raw = parent->syscall_regs;
    unsigned long pbase = (unsigned long)(uintptr_t)parent->low_stack;
    unsigned long ptop = pbase + SIM_CTX_STACK_SIZE;
#ifdef _WIN32
    ptop -= 0x1000;
#endif
    unsigned long cbase = (unsigned long)(uintptr_t)stack;
    unsigned long delta = cbase - pbase;
#if defined(__x86_64__) || defined(_M_X64)
    unsigned long sp = (unsigned long)raw.rsp;
#elif defined(__aarch64__) || defined(_M_ARM64)
    unsigned long sp = (unsigned long)raw.sp;
#else
#error "unsupported host architecture"
#endif
    if (sp < pbase || sp >= ptop) {
        memset(child, 0, sizeof(*child));
        child->state = CTX_FREE;
        sim_unlock();
        return OA_CONTEXT_EINVAL;
    }
    unsigned long len = ptop - sp;
    unsigned long csp = cbase + (sp - pbase);
    memcpy((void *)(uintptr_t)csp, (const void *)(uintptr_t)sp, len);
    relocate_stack_words(csp, len, pbase, ptop, delta);

#if defined(__x86_64__) || defined(_M_X64)
    raw.rax = relocate_stack_value(raw.rax, pbase, ptop, delta);
    raw.rbx = relocate_stack_value(raw.rbx, pbase, ptop, delta);
    raw.rcx = relocate_stack_value(raw.rcx, pbase, ptop, delta);
    raw.rdx = relocate_stack_value(raw.rdx, pbase, ptop, delta);
    raw.rsi = relocate_stack_value(raw.rsi, pbase, ptop, delta);
    raw.rdi = relocate_stack_value(raw.rdi, pbase, ptop, delta);
    raw.rbp = relocate_stack_value(raw.rbp, pbase, ptop, delta);
    raw.r8 = relocate_stack_value(raw.r8, pbase, ptop, delta);
    raw.r9 = relocate_stack_value(raw.r9, pbase, ptop, delta);
    raw.r10 = relocate_stack_value(raw.r10, pbase, ptop, delta);
    raw.r11 = relocate_stack_value(raw.r11, pbase, ptop, delta);
    raw.r12 = relocate_stack_value(raw.r12, pbase, ptop, delta);
    raw.r13 = relocate_stack_value(raw.r13, pbase, ptop, delta);
    raw.r14 = relocate_stack_value(raw.r14, pbase, ptop, delta);
    raw.r15 = relocate_stack_value(raw.r15, pbase, ptop, delta);
    unsigned long pc = (unsigned long)raw.rip;
    raw.rax = 0;
    raw.rsp = csp;
#elif defined(__aarch64__) || defined(_M_ARM64)
    for (int i = 1; i <= 29; i++) {
        raw.x[i] = relocate_stack_value(raw.x[i], pbase, ptop, delta);
    }
    unsigned long pc = (unsigned long)raw.x[30];
    raw.x[0] = 0;
    raw.sp = csp;
#endif
    child->resume_regs = raw;
    child->resume_valid = 1;
    context_frame_set(child->frame, OA_CONTEXT_REG_RETURN, 0);

    unsigned long elf_base =
        (unsigned long)((unsigned long long)pc &
                        ~(unsigned long long)0x3FFFFFULL);
    sim_mem_group_t *group = parent->mem_group;
    if (!group) {
        group = mem_group_get_locked(elf_base);
        if (!group) {
            memset(child, 0, sizeof(*child));
            child->state = CTX_FREE;
            sim_unlock();
            return OA_CONTEXT_ENOSPC;
        }
        group->resident = (struct oa_context *)parent;
        parent->mem_group = group;
        group->members++;
    } else if (group->elf_base != elf_base) {
        memset(child, 0, sizeof(*child));
        child->state = CTX_FREE;
        sim_unlock();
        return OA_CONTEXT_EINVAL;
    }
    if (mem_alloc_shadows_locked(parent) != 0) {
        if (parent->mem_group == group && group->members == 1) {
            mem_detach_locked(parent);
        }
        memset(child, 0, sizeof(*child));
        child->state = CTX_FREE;
        sim_unlock();
        return -12;
    }
    child->mem_group = group;
    group->members++;
    if (mem_alloc_shadows_locked(child) != 0) {
        mem_detach_locked(child);
        memset(child, 0, sizeof(*child));
        child->state = CTX_FREE;
        sim_unlock();
        return -12;
    }
    memcpy(child->shadow_elf, (const void *)(uintptr_t)group->elf_base,
           group->elf_size);
    memcpy(child->shadow_mmap, (const void *)(uintptr_t)SIM_MMAP_SNAP_BASE,
           SIM_MMAP_SNAP_SIZE);
    *out = child;
    sim_unlock();
    return OA_CONTEXT_OK;
}

void context_switch(oa_context_t next) {
    (void)next;
}

void *context_activate(oa_context_t next) {
    if (!g_initialized || !next || !valid_slot(next) ||
        next->state == CTX_FREE) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    if (cpu >= SIM_CPUS) {
        cpu = 0;
    }
    sim_context_t *ctx = (sim_context_t *)next;
    if (ctx->aspace && g_aspace_switch) {
        if (g_aspace_switch(ctx->aspace) != 0) {
            return 0;
        }
    }
    oa_context_t prev = g_current_ctx[cpu];
    if (prev && prev != next) {
        sim_context_t *prev_ctx = (sim_context_t *)prev;
        if (prev_ctx->state == CTX_RUNNING) {
            prev_ctx->state = CTX_READY;
        }
    }
    ctx->state = CTX_RUNNING;
    ctx->assigned_cpu = (int)cpu;
    g_current_ctx[cpu] = next;
    if (ensure_thread(ctx) != 0) {
        return 0;
    }
    return ctx->frame;
}

void context_deactivate(void) {
    if (!g_initialized) {
        return;
    }
    unsigned int cpu = cpu_id();
    if (cpu >= SIM_CPUS) {
        cpu = 0;
    }
    oa_context_t prev = g_current_ctx[cpu];
    if (prev) {
        sim_context_t *prev_ctx = (sim_context_t *)prev;
        if (prev_ctx->state == CTX_RUNNING) {
            prev_ctx->state = CTX_READY;
        }
    }
    g_current_ctx[cpu] = 0;
}

oa_context_t context_current(void) {
    if (!g_initialized) {
        return 0;
    }
    unsigned int cpu = cpu_id();
    if (cpu >= SIM_CPUS) {
        cpu = 0;
    }
    return g_current_ctx[cpu];
}

int context_destroy(oa_context_t ctx_arg) {
    if (!ctx_arg || !valid_slot(ctx_arg)) {
        return OA_CONTEXT_EINVAL;
    }
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    sim_lock();
    if (!ctx->used) {
        sim_unlock();
        return OA_CONTEXT_EINVAL;
    }
    for (int i = 0; i < SIM_CPUS; i++) {
        if (g_current_ctx[i] == ctx_arg || g_cpu_active[i] == ctx_arg) {
            sim_unlock();
            return OA_CONTEXT_EBUSY;
        }
    }
    if (ctx->thread_started && !ctx->thread_done) {
        sim_unlock();
        return OA_CONTEXT_EBUSY;
    }
    mem_detach_locked(ctx);
    memset(ctx, 0, sizeof(*ctx));
    ctx->state = CTX_FREE;
    sim_unlock();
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
        ctx->user_mode && !ctx->thread_started) {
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

static void app_entry_call(sim_context_t *ctx) {
    if (ctx->user_mode) {
        void (*entry)(int, char **, char **) =
            (void (*)(int, char **, char **))ctx->entry;
        entry(ctx->argc, ctx->argv, ctx->envp);
    } else {
        ctx->entry(ctx->arg);
    }
}

extern long sim_syscall_enter(unsigned int nr, long a0, long a1, long a2,
                              long a3, long a4, long a5);

static void context_sim_thread_entry(sim_context_t *ctx) {
    tls_self = (oa_context_t)ctx;
    sim_lock();
    for (;;) {
        if (ctx->thread_done) {
            sim_unlock();
            sim_thread_exit();
        }
        int c = ctx->assigned_cpu;
        if (c >= 0 && c < SIM_CPUS &&
            g_cpu_active[c] == (oa_context_t)ctx) {
            break;
        }
        sim_cond_wait(ctx);
    }
    int run_cpu = ctx->assigned_cpu;
    sim_unlock();
    cpu_sim_set_id((unsigned int)(run_cpu >= 0 ? run_cpu : 0));
    if (ctx->resume_valid) {
        ctx->resume_valid = 0;
        sim_user_resume(&ctx->resume_regs);
    }
    app_entry_call(ctx);
    /* Application returned without calling oa_exit: report exit 0. */
    sim_syscall_enter(60, 0, 0, 0, 0, 0, 0);
    sim_thread_exit();
}

int context_sim_is_user(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx && ctx->user_mode;
}

unsigned long context_sim_entry(oa_context_t ctx_arg) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    return ctx ? (unsigned long)(uintptr_t)ctx->entry : 0;
}

void context_sim_start_first(void) {
    /* Kept for API compatibility; vCPU workers start contexts explicitly. */
}

void context_sim_cpu_run(oa_context_t ctx_arg, unsigned int cpu) {
    sim_context_t *ctx = (sim_context_t *)ctx_arg;
    if (!ctx || cpu >= SIM_CPUS) {
        return;
    }
    sim_lock();
    mem_swap_in_locked(ctx);
    ctx->assigned_cpu = (int)cpu;
    g_cpu_active[cpu] = ctx_arg;
    sim_cond_signal(ctx);
    while (g_cpu_active[cpu] == ctx_arg && !ctx->thread_done) {
        sim_cpu_cv_wait((int)cpu);
    }
    sim_unlock();
}

void context_sim_handoff(oa_context_t self_arg) {
    sim_context_t *self = (sim_context_t *)self_arg;
    if (!self) {
        return;
    }
    sim_lock();
    int cpu = self->assigned_cpu;
    if (cpu >= 0 && cpu < SIM_CPUS && g_cpu_active[cpu] == self_arg) {
        g_cpu_active[cpu] = 0;
    }
    sim_cpu_cv_signal(cpu);
    while (!ctx_is_active(self_arg) && !self->thread_done) {
        sim_cond_wait(self);
    }
    int next_cpu = self->assigned_cpu;
    sim_unlock();
    tls_self = self_arg;
    cpu_sim_set_id((unsigned int)(next_cpu >= 0 ? next_cpu : 0));
}

static void __attribute__((noreturn)) context_sim_thread_done_common(sim_context_t *self) {
    sim_lock();
    int cpu = self->assigned_cpu;
    if (cpu >= 0 && cpu < SIM_CPUS &&
        g_cpu_active[cpu] == (oa_context_t)self) {
        g_cpu_active[cpu] = 0;
    }
    self->thread_done = 1;
    sim_cpu_cv_signal(cpu);
    if (g_active_threads > 0) {
        g_active_threads--;
    }
    int last = g_active_threads == 0;
    sim_unlock();
    if (last) {
        extern void sim_kernel_quit(void) __attribute__((weak));
        if (sim_kernel_quit) {
            sim_kernel_quit();
        }
#ifdef _WIN32
        ExitProcess(0);
#else
        _exit(0);
#endif
    }
    sim_thread_exit();
}

void context_sim_finish(oa_context_t self_arg) {
    context_sim_thread_done_common((sim_context_t *)self_arg);
}

void context_sim_idle_exit(void) {
    sim_context_t *self = (sim_context_t *)tls_self;
    if (!self) {
        sim_thread_sleep_forever();
    }
    context_sim_thread_done_common(self);
}

void context_sim_boot_wait(void) {
    sim_thread_sleep_forever();
}

static void copy_args_from_frame(sim_context_t *ctx) {
    unsigned long argc = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG0);
    unsigned long argv = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG1);
    unsigned long envp = read_frame_word(ctx->frame, OA_CONTEXT_REG_ARG2);
    copy_args_from_stack(ctx, argc, argv, envp);
}

void context_sim_prepare_exec(oa_context_t self_arg) {
    sim_context_t *ctx = (sim_context_t *)self_arg;
    if (ctx) {
        sim_lock();
        mem_detach_locked(ctx);
        sim_unlock();
        ctx->resume_valid = 0;
        copy_args_from_frame(ctx);
    }
}

int context_sim_run_exec(oa_context_t self_arg) {
    sim_context_t *ctx = (sim_context_t *)self_arg;
    if (!ctx || !ctx->user_mode) {
        return -22;
    }
    unsigned long pc = read_frame_word(ctx->frame, OA_CONTEXT_REG_PC);
    if (!pc) {
        return -22;
    }
    void (*entry)(int, char **, char **) =
        (void (*)(int, char **, char **))(uintptr_t)pc;
    entry(ctx->argc, ctx->argv, ctx->envp);
    return 0;
}
