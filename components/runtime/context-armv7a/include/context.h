/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * context.v1 (extended): complete task context for ARMv7-A (32-bit USR/SVC).
 * Owns full USR/SVC trap frames, cooperative switch frames, address-space
 * binding and per-CPU current task tracking.
 */

#ifndef OA_CONTEXT_H
#define OA_CONTEXT_H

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

/* Architecture-neutral register roles used by syscall/signal paths. */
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

/* Full ARMv7-A trap frame (20 words, 80 bytes):
 *   word 0..12 : r0-r12
 *   word 13    : r13 (sp_usr for USR frames, sp_svc for SVC frames)
 *   word 14    : r14 (lr_usr / lr_svc)
 *   word 15    : pc
 *   word 16    : cpsr
 *   word 17..19: reserved/alignment
 * User syscall ABI: r7=nr, r0..r5=args, r0=return value.
 */
#define OA_CONTEXT_FRAME_SIZE 80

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

/* Shared frame helpers used by exception.v1 provider and context provider. */
void *context_frame_alloc(void *stack, unsigned long stack_size);
void context_frame_init_kernel(void *frame, oa_context_entry_t entry,
                               void *arg);
void context_frame_init_user(void *frame, oa_context_entry_t entry,
                             void *arg, void *user_stack_top);

#endif
