/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#include "exception.h"
#include "cpu.h"

static exception_dispatch_t g_dispatch;

int exception_init(void) {
    unsigned long sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr &= ~(1UL << 13); /* low vectors at 0x00000000 */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr) : "memory");
    cpu_barrier();
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    unsigned long dfsr;
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(dfsr));
    return dfsr;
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
    unsigned long top = ((unsigned long)stack + stack_size) & ~7UL;
    unsigned long *frame =
        (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);
    for (int i = 0; i < (int)(OA_EXCEPTION_FRAME_SIZE / sizeof(unsigned long));
         i++) {
        frame[i] = 0;
    }
    frame[0] = (unsigned long)arg;
    frame[13] = (unsigned long)entry;
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    for (;;) {
        cpu_wfi();
    }
}
