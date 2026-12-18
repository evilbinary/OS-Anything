/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Minimal ESP32 / ESP32-C3 interrupt-controller contract backend.
 * Interrupt matrix / PLIC-style routing will be added with the timer driver.
 */

#include "intc.h"

static unsigned long g_gicd;
static unsigned long g_gicc;
static unsigned int g_enabled[(256 + 31) / 32];

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    g_gicd = gicd_base;
    g_gicc = gicc_base;
    return intc_init();
}

int intc_init(void) {
    for (unsigned int i = 0; i < 256 / 32; i++) {
        g_enabled[i] = 0;
    }
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq >= 256) {
        return -22;
    }
    g_enabled[irq / 32] |= 1u << (irq % 32);
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq >= 256) {
        return -22;
    }
    g_enabled[irq / 32] &= ~(1u << (irq % 32));
    return 0;
}

unsigned int intc_ack(void) {
    (void)g_gicd;
    (void)g_gicc;
    return 1020;
}

void intc_eoi(unsigned int irq) {
    (void)irq;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}
