/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#include "exception.h"
#include "context.h"
#include "cpu.h"

#define OA_SSTATUS_FS_INITIAL (1UL << 13)

static exception_dispatch_t g_dispatch;

extern char trap_vector[];

int exception_init(void) {
    __asm__ volatile("csrw stvec, %0" :: "r"((unsigned long)trap_vector));
    __asm__ volatile("csrs sstatus, %0" :: "r"(OA_SSTATUS_FS_INITIAL)
                     : "memory");
    cpu_barrier();
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    unsigned long scause;
    __asm__ volatile("csrr %0, scause" : "=r"(scause));
    return scause;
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
    unsigned long top = ((unsigned long)stack + stack_size) & ~15UL;
    ((unsigned long *)frame)[30] = top;
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    cpu_halt();
}
