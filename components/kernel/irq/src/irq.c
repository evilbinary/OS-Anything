/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "irq.h"
#include "intc.h"

#define OA_IRQ_MAX 256

static oa_irq_handler_t g_handlers[OA_IRQ_MAX];
static void *g_args[OA_IRQ_MAX];

int irq_init(void) {
    for (int i = 0; i < OA_IRQ_MAX; i++) {
        g_handlers[i] = 0;
        g_args[i] = 0;
    }
    return intc_init();
}

int irq_register(unsigned int irq, oa_irq_handler_t handler, void *arg) {
    if (irq >= OA_IRQ_MAX || !handler) {
        return -22;
    }
    g_handlers[irq] = handler;
    g_args[irq] = arg;
    return 0;
}

int irq_enable(unsigned int irq) {
    return intc_enable(irq);
}

int irq_disable(unsigned int irq) {
    return intc_disable(irq);
}

void irq_dispatch(unsigned int irq) {
    if (irq < OA_IRQ_MAX && g_handlers[irq]) {
        g_handlers[irq](irq, g_args[irq]);
    }
}

void irq_eoi(unsigned int irq) {
    intc_eoi(irq);
}
