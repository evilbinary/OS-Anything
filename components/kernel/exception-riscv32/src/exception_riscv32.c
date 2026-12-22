/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32-C3 RISC-V 32 exception adapter for the generic baremetal kernel.
 */

#include "exception.h"
#include "cpu.h"

static exception_dispatch_t g_dispatch;

extern char oa_trap_vector[];

int exception_init(void) {
    /* ESP32-C3 uses the vectored mtvec layout (MODE=1). */
    __asm__ volatile("csrw mtvec, %0" ::
                     "r"(((unsigned long)oa_trap_vector) | 1UL) : "memory");
    cpu_barrier();
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    unsigned long mcause = 0;
    __asm__ volatile("csrr %0, mcause" : "=r"(mcause));
    return mcause;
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
