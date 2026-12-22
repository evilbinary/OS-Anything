/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32 Xtensa exception adapter for the generic baremetal kernel.
 * Real interrupt vectoring/PendSV-style context switching for Xtensa is
 * intentionally deferred; the contract is ready for the kernel.
 */

#include "exception.h"
#include "cpu.h"

static exception_dispatch_t g_dispatch;

int exception_init(void) {
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    return 0;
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
    for (int i = 0; i < OA_EXCEPTION_FRAME_SIZE / (int)sizeof(unsigned long);
         i++) {
        frame[i] = 0;
    }
    frame[0] = (unsigned long)arg;
    frame[1] = (unsigned long)entry;
    frame[3] = top;
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    cpu_halt();
}
