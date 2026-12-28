/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "intc.h"

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    (void)gicd_base;
    (void)gicc_base;
    return 0;
}

int intc_init(void) {
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    (void)irq;
    return 0;
}

int intc_disable(unsigned int irq) {
    (void)irq;
    return 0;
}

unsigned int intc_ack(void) {
    return 1020U;
}

void intc_eoi(unsigned int irq) {
    (void)irq;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return 0;
}
