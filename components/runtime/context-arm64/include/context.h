/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_CONTEXT_H
#define OA_CONTEXT_H

typedef struct oa_context *oa_context_t;
typedef void (*oa_context_entry_t)(void *);

#define OA_CONTEXT_EINVAL (-22)
#define OA_CONTEXT_EBUSY (-16)
#define OA_CONTEXT_ENOSPC (-28)
#define OA_CONTEXT_ENOTSUP (-95)

#define OA_CONTEXT_FLAG_NONE 0u
#define OA_CONTEXT_FLAG_FPU (1u << 0)

#define OA_CONTEXT_CAP_FPU (1ul << 0)
#define OA_CONTEXT_CAP_IRQ (1ul << 1)
#define OA_CONTEXT_CAP_ASPACE (1ul << 2)

int context_init(void);
unsigned int context_capacity(void);
int context_create(oa_context_entry_t entry,
                   void *arg,
                   void *stack,
                   unsigned long stack_size,
                   unsigned int flags,
                   oa_context_t *out);
void context_switch(oa_context_t next);
oa_context_t context_current(void);
int context_destroy(oa_context_t ctx);
unsigned long context_caps(void);
unsigned long context_stack_peak(oa_context_t ctx);

#endif
