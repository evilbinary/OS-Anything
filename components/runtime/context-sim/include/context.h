/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_CONTEXT_H
#define OA_CONTEXT_H

#if defined(__x86_64__) || defined(_M_X64)
typedef struct sim_syscall_regs {
    unsigned long long rsp;
    unsigned long long rip;
    unsigned long long rax;
    unsigned long long rbx;
    unsigned long long rcx;
    unsigned long long rdx;
    unsigned long long rsi;
    unsigned long long rdi;
    unsigned long long rbp;
    unsigned long long r8;
    unsigned long long r9;
    unsigned long long r10;
    unsigned long long r11;
    unsigned long long r12;
    unsigned long long r13;
    unsigned long long r14;
    unsigned long long r15;
} sim_syscall_regs_t;
#elif defined(__aarch64__) || defined(_M_ARM64)
typedef struct sim_syscall_regs {
    unsigned long long x[31];
    unsigned long long sp;
} sim_syscall_regs_t;
#else
#error "unsupported host architecture for sim_syscall_regs_t"
#endif

typedef struct oa_context *oa_context_t;
typedef void (*oa_context_entry_t)(void *);
typedef int (*oa_context_aspace_switch_t)(void *space);

#define OA_CONTEXT_OK 0
#define OA_CONTEXT_EINVAL (-22)
#define OA_CONTEXT_EBUSY (-16)
#define OA_CONTEXT_ENOSPC (-28)
#define OA_CONTEXT_ENOTSUP (-95)

#define OA_CONTEXT_FLAG_NONE 0u
#define OA_CONTEXT_FLAG_FPU (1u << 0)
#define OA_CONTEXT_FLAG_USER (1u << 1)
#define OA_CONTEXT_FLAG_ASPACE (1u << 2)
#define OA_CONTEXT_FLAG_KERNEL (1u << 3)

#define OA_CONTEXT_CAP_FPU (1ul << 0)
#define OA_CONTEXT_CAP_IRQ (1ul << 1)
#define OA_CONTEXT_CAP_ASPACE (1ul << 2)
#define OA_CONTEXT_CAP_SMP (1ul << 3)

enum {
    OA_CONTEXT_REG_ARG0 = 0,
    OA_CONTEXT_REG_ARG1,
    OA_CONTEXT_REG_ARG2,
    OA_CONTEXT_REG_ARG3,
    OA_CONTEXT_REG_ARG4,
    OA_CONTEXT_REG_ARG5,
    OA_CONTEXT_REG_RETURN,
    OA_CONTEXT_REG_FP,
    OA_CONTEXT_REG_LR,
    OA_CONTEXT_REG_SP,
    OA_CONTEXT_REG_PC,
    OA_CONTEXT_REG_PSR,
    OA_CONTEXT_REG_SYSCALL_NR,
    OA_CONTEXT_REG_SYSCALL_ARG0,
    OA_CONTEXT_REG_SYSCALL_ARG1,
    OA_CONTEXT_REG_SYSCALL_ARG2,
    OA_CONTEXT_REG_SYSCALL_ARG3,
    OA_CONTEXT_REG_SYSCALL_ARG4,
    OA_CONTEXT_REG_SYSCALL_ARG5,
    OA_CONTEXT_REG_TLS,
    OA_CONTEXT_REG_COUNT
};

#define OA_CONTEXT_FRAME_SIZE 800

int context_init(void);
unsigned int context_capacity(void);

int context_create(oa_context_entry_t entry,
                   void *arg,
                   void *stack,
                   unsigned long stack_size,
                   unsigned int flags,
                   oa_context_t *out);

int context_create_user(oa_context_entry_t entry,
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size,
                        void *aspace,
                        unsigned int flags,
                        oa_context_t *out);

int context_clone(oa_context_t parent,
                  void *kernel_stack,
                  unsigned long kernel_stack_size,
                  void *aspace,
                  oa_context_t *out);

void context_switch(oa_context_t next);
void *context_activate(oa_context_t next);
void context_deactivate(void);
oa_context_t context_current(void);
int context_destroy(oa_context_t ctx);
unsigned long context_caps(void);
unsigned long context_stack_peak(oa_context_t ctx);

int context_bind_aspace(oa_context_t ctx, void *aspace);
void *context_aspace(oa_context_t ctx);
void context_set_aspace_switch(oa_context_aspace_switch_t fn);

int context_bind_frame(oa_context_t ctx, void *frame);
void *context_frame(oa_context_t ctx);
unsigned long context_frame_size(void);
int context_frame_get(const void *frame, unsigned int reg,
                      unsigned long *value);
int context_frame_set(void *frame, unsigned int reg, unsigned long value);
int context_get_reg(oa_context_t ctx, unsigned int reg,
                    unsigned long *value);
int context_set_reg(oa_context_t ctx, unsigned int reg, unsigned long value);
int context_set_tls(oa_context_t ctx, unsigned long tls);
unsigned long context_get_tls(oa_context_t ctx);

void *context_frame_alloc(void *stack, unsigned long stack_size);
void context_frame_init_kernel(void *frame, oa_context_entry_t entry,
                               void *arg);
void context_frame_init_user(void *frame, oa_context_entry_t entry,
                             void *arg, void *user_stack_top);

/* Host-sim scheduler bridge used by exception-sim and the boot stub. */
void context_sim_start_first(void);
void context_sim_cpu_run(oa_context_t ctx, unsigned int cpu);
void context_sim_handoff(oa_context_t self);
void context_sim_finish(oa_context_t self) __attribute__((noreturn));
void context_sim_idle_exit(void) __attribute__((noreturn));
void context_sim_boot_wait(void);
void context_sim_prepare_exec(oa_context_t self);
int context_sim_run_exec(oa_context_t self);
int context_sim_is_user(oa_context_t ctx);
unsigned long context_sim_entry(oa_context_t ctx);
void context_sim_note_syscall(const void *raw_regs);
void context_sim_clear_syscall(void);

#endif
