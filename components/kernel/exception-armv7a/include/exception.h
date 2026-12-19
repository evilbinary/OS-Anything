/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 */

#ifndef OA_EXCEPTION_H
#define OA_EXCEPTION_H

#define OA_EXCEPTION_FRAME_SIZE 80

typedef void *(*exception_dispatch_t)(void *frame);

int exception_init(void);
int exception_set_dispatch(exception_dispatch_t fn);
unsigned long exception_esr(void);
unsigned long exception_fault_addr(void);
int exception_irq_enable(void);
int exception_irq_disable(void);

void *exception_frame_create(void (*entry)(void *),
                             void *arg,
                             void *stack,
                             unsigned long stack_size);

void exception_resume(void *frame) __attribute__((noreturn));

void *exception_entry(void *frame);

/* ARMv7-A vector entry helpers (called from vectors.S). */
void *exception_sync_svc(void *frame);
void *exception_sync_dabt(void *frame);
void *exception_sync_pabt(void *frame);
void *exception_sync_und(void *frame);

#endif
