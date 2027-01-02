/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * AArch64 EL2 exception entry: VBAR_EL2 installation, trap frame dispatch
 * and the EL1 guest entry helper.
 */

#include "exception_el2.h"

extern char el2_vectors[];

static exception_el2_dispatch_t g_el2_dispatch;

int exception_el2_init(void) {
    unsigned long vbar = (unsigned long)el2_vectors;
    __asm__ volatile("msr vbar_el2, %0\nisb\n" : : "r"(vbar) : "memory");
    return 0;
}

int exception_el2_set_dispatch(exception_el2_dispatch_t fn) {
    g_el2_dispatch = fn;
    return 0;
}

unsigned long exception_el2_esr(void) {
    unsigned long v;
    __asm__ volatile("mrs %0, esr_el2" : "=r"(v));
    return v;
}

unsigned long exception_el2_far(void) {
    unsigned long v;
    __asm__ volatile("mrs %0, far_el2" : "=r"(v));
    return v;
}

unsigned long exception_el2_hpfar(void) {
    unsigned long v;
    __asm__ volatile("mrs %0, hpfar_el2" : "=r"(v));
    return v;
}

void *exception_el2_dispatch(void *raw_frame, unsigned int kind) {
    struct exception_el2_frame *frame = (struct exception_el2_frame *)raw_frame;
    if (g_el2_dispatch) {
        void *next = g_el2_dispatch(frame, kind);
        if (next) {
            return next;
        }
    }
    return frame;
}

void exception_el2_enter(unsigned long entry, unsigned long spsr,
                         unsigned long arg) {
    __asm__ volatile(
        "msr elr_el2, %0\n"
        "msr spsr_el2, %1\n"
        "mov x0, %2\n"
        "mov x1, xzr\n"
        "mov x2, xzr\n"
        "mov x3, xzr\n"
        "isb\n"
        "eret\n"
        :
        : "r"(entry), "r"(spsr), "r"(arg)
        : "x0", "x1", "x2", "x3", "memory");
    __builtin_unreachable();
}
