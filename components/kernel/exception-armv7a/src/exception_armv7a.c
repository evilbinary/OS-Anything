/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A exception support: VBAR installation, synthetic ESR for the
 * microkernel sync path and fault address helpers.
 */

#include "exception.h"
#include "cpu.h"

extern char vector_table[];
extern void *sync_entry(void *frame);
extern void *irq_entry(void *frame);
extern void exception_cpu_init(void);

static exception_dispatch_t g_dispatch;
static volatile unsigned long g_esr[4];

static unsigned int esr_slot(void) {
    return cpu_id() & 3U;
}

int exception_init(void) {
    unsigned long sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr &= ~(1UL << 13); /* SCTLR.V=0 so VBAR selects the vector base */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c12, c0, 0"
                     :: "r"((unsigned long)vector_table) : "memory");
    exception_cpu_init();
    cpu_barrier();
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    return g_esr[esr_slot()];
}

unsigned long exception_fault_addr(void) {
    unsigned int ec = (unsigned int)((g_esr[esr_slot()] >> 26) & 0x3fUL);
    unsigned long addr = 0;
    if (ec == 0x24) {
        __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(addr));
    } else if (ec == 0x20) {
        __asm__ volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(addr));
    }
    return addr;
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

void *exception_sync_svc(void *frame) {
    g_esr[esr_slot()] = 0x15UL << 26; /* SVC */
    return sync_entry(frame);
}

void *exception_sync_dabt(void *frame) {
    g_esr[esr_slot()] = 0x24UL << 26; /* Data abort */
    return sync_entry(frame);
}

void *exception_sync_pabt(void *frame) {
    g_esr[esr_slot()] = 0x20UL << 26; /* Prefetch abort */
    return sync_entry(frame);
}

void *exception_sync_und(void *frame) {
    g_esr[esr_slot()] = 0x00UL << 26; /* Unknown/undefined */
    return sync_entry(frame);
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
    frame[0] = (unsigned long)arg;
    frame[15] = (unsigned long)entry;
    frame[16] = 0x13UL | 0xc0UL;
    return frame;
}
