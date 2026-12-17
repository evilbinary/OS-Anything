/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#include "exception.h"
#include "cpu.h"

static exception_dispatch_t g_dispatch;

extern char trap_vector[];

int exception_init(void) {
    __asm__ volatile("csrw stvec, %0" :: "r"((unsigned long)trap_vector));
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
    unsigned long top = ((unsigned long)stack + stack_size) & ~15UL;
    unsigned long *frame =
        (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);
    for (int i = 0; i < (int)(OA_EXCEPTION_FRAME_SIZE / sizeof(unsigned long));
         i++) {
        frame[i] = 0;
    }
    /* Slot 8 is a0, slot 31 is sepc in the trap save layout. */
    frame[8] = (unsigned long)arg;
    frame[31] = (unsigned long)entry;
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    cpu_halt();
}
