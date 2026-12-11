/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "exception.h"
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
    unsigned long top = ((unsigned long)stack + stack_size) & ~15UL;
    unsigned long *frame = (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);

    for (int i = 0; i < (int)(OA_EXCEPTION_FRAME_SIZE / 8); i++) {
        frame[i] = 0;
    }

    frame[0] = (unsigned long)arg;        /* x0 */
    frame[31] = (unsigned long)entry;     /* ELR_EL1 */
    frame[32] = 0x5;                      /* EL1h, DAIF unmasked */
    frame[33] = 0;                        /* SP_EL0 */
    return frame;
}

void *exception_frame_create_user(void (*entry)(void *),
                                  void *arg,
                                  void *kernel_stack,
                                  unsigned long kernel_stack_size,
                                  void *user_stack,
                                  unsigned long user_stack_size) {
    unsigned long top = ((unsigned long)kernel_stack + kernel_stack_size) & ~15UL;
    unsigned long *frame = (unsigned long *)(top - OA_EXCEPTION_FRAME_SIZE);

    for (int i = 0; i < (int)(OA_EXCEPTION_FRAME_SIZE / 8); i++) {
        frame[i] = 0;
    }

    frame[0] = (unsigned long)arg;        /* x0 */
    frame[31] = (unsigned long)entry;     /* ELR_EL1 */
    frame[32] = 0x0;                      /* EL0t, IRQ enabled */
    frame[33] = ((unsigned long)user_stack + user_stack_size) & ~15UL;
    return frame;
}
