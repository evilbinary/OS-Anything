/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_EXCEPTION_H
#define OA_EXCEPTION_H

#include "context.h"

#define OA_EXCEPTION_FRAME_SIZE OA_CONTEXT_FRAME_SIZE

typedef void *(*exception_dispatch_t)(void *frame);

int exception_init(void);
int exception_set_dispatch(exception_dispatch_t fn);
unsigned long exception_esr(void);
int exception_irq_enable(void);
int exception_irq_disable(void);

void *exception_frame_create(void (*entry)(void *),
                             void *arg,
                             void *stack,
                             unsigned long stack_size);

void *exception_frame_create_user(void (*entry)(void *),
                                  void *arg,
                                  void *kernel_stack,
                                  unsigned long kernel_stack_size,
                                  void *user_stack,
                                  unsigned long user_stack_size);

void exception_resume(void *frame) __attribute__((noreturn));

void *exception_entry(void *frame);

#endif
