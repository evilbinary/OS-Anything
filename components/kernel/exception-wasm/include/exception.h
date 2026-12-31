/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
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

/* Standard syscall trap used by libuser/backend/wasm (no host imports). */
long oa_wasm_syscall_trap(unsigned int nr, long a0, long a1, long a2,
                          long a3, long a4, long a5);

/* C++ wasm-EH helpers (exception_wasm_eh.cpp). */
int oa_wasm_call_protected(void *entry, int argc, char **argv,
                           char **envp);
void oa_wasm_unwind(int reason) __attribute__((noreturn));
void oa_wasm_quit(void) __attribute__((noreturn));
int oa_wasm_boot_guard(void (*fn)(void *), void *arg);

/* Console input suspension: reason 3 unwinds to the host, which feeds the
 * next terminal line and resumes the waiting process. */
void oa_wasm_record_console_wait(void);
int oa_wasm_resume_console(void);

/* Park the current foreground child as a resident blocked process while the
 * waiting parent resumes (used by persistent desktop apps in wasm). */
void oa_wasm_park(void);

#endif
