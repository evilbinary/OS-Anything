/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#include "exception.h"
#include "cpu.h"

#define IDT_ENTRIES 256
#define IDT_STUBS 48
#define KERNEL_CS 0x08UL
#define KERNEL_DS 0x10UL

typedef struct {
    unsigned short offset_low;
    unsigned short selector;
    unsigned char zero;
    unsigned char type_attr;
    unsigned short offset_high;
} __attribute__((packed)) idt_entry_t;

typedef struct {
    unsigned short limit;
    unsigned long base;
} __attribute__((packed)) idt_ptr_t;

static idt_entry_t g_idt[IDT_ENTRIES] __attribute__((aligned(16)));
static idt_ptr_t g_idtr;
static exception_dispatch_t g_dispatch;

extern const unsigned long isr_stub_table[IDT_STUBS];

int exception_init(void) {
    for (int i = 0; i < IDT_ENTRIES; i++) {
        g_idt[i].offset_low = 0;
        g_idt[i].selector = KERNEL_CS;
        g_idt[i].zero = 0;
        g_idt[i].type_attr = 0;
        g_idt[i].offset_high = 0;
    }
    for (int i = 0; i < IDT_STUBS; i++) {
        unsigned long addr = isr_stub_table[i];
        g_idt[i].offset_low = (unsigned short)(addr & 0xFFFFUL);
        g_idt[i].selector = KERNEL_CS;
        g_idt[i].zero = 0;
        g_idt[i].type_attr = 0x8E; /* present, DPL0, 32-bit interrupt gate */
        g_idt[i].offset_high = (unsigned short)((addr >> 16) & 0xFFFFUL);
    }
    g_idtr.limit = (unsigned short)(sizeof(g_idt) - 1);
    g_idtr.base = (unsigned long)g_idt;
    __asm__ volatile("lidt %0" :: "m"(g_idtr) : "memory");
    cpu_barrier();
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
    for (int i = 0; i < (int)(OA_EXCEPTION_FRAME_SIZE / sizeof(unsigned long));
         i++) {
        frame[i] = 0;
    }
    /* pushal order: edi,esi,ebp,esp,ebx,edx,ecx,eax; vector, error, eip,cs,eflags. */
    frame[0] = (unsigned long)arg;    /* edi */
    frame[8] = 0;                     /* vector */
    frame[9] = 0;                     /* error code */
    frame[10] = (unsigned long)entry; /* eip */
    frame[11] = KERNEL_CS;            /* cs */
    frame[12] = 0x202UL;              /* eflags: IF set */
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    cpu_halt();
}
