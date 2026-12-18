/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_INTC_H
#define OA_INTC_H

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base);
int intc_init(void);
int intc_cpu_init(void);
int intc_enable(unsigned int irq);
int intc_disable(unsigned int irq);
unsigned int intc_ack(void);
void intc_eoi(unsigned int irq);
int intc_send_ipi(unsigned int cpu, unsigned int irq);

#endif
