/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "exception.h"
#include "context.h"
#include "cpu.h"

static exception_dispatch_t g_dispatch;

extern char vector_table[];

int exception_init(void) {
    __asm__ volatile("msr vbar_el1, %0" :: "r"((unsigned long)vector_table));
    cpu_barrier();
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    unsigned long esr;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    return esr;
}

int exception_irq_enable(void) {
    cpu_irq_enable();
    return 0;
}

int exception_irq_disable(void) {
    cpu_irq_disable();
    return 0;
}

void *exception_entry(void *frame) {
    if (g_dispatch) {
        return g_dispatch(frame);
    }
    return frame;
}

void *exception_frame_create(void (*entry)(void *),
                             void *arg,
                             void *stack,
                             unsigned long stack_size) {
    if (!entry || !stack || stack_size < OA_EXCEPTION_FRAME_SIZE) {
        return 0;
    }
    void *frame = context_frame_alloc(stack, stack_size);
    if (!frame) {
        return 0;
    }
    context_frame_init_kernel(frame, entry, arg);
    return frame;
}

void *exception_frame_create_user(void (*entry)(void *),
                                  void *arg,
                                  void *kernel_stack,
                                  unsigned long kernel_stack_size,
                                  void *user_stack,
                                  unsigned long user_stack_size) {
    if (!entry || !kernel_stack || kernel_stack_size < OA_EXCEPTION_FRAME_SIZE) {
        return 0;
    }
    void *frame = context_frame_alloc(kernel_stack, kernel_stack_size);
    if (!frame) {
        return 0;
    }
    unsigned long top = ((unsigned long)user_stack + user_stack_size) & ~15UL;
    context_frame_init_user(frame, entry, arg, (void *)top);
    return frame;
}
