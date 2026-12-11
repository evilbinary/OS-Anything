/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_IRQ_H
#define OA_IRQ_H

typedef void (*oa_irq_handler_t)(unsigned int irq, void *arg);

int irq_init(void);
int irq_register(unsigned int irq, oa_irq_handler_t handler, void *arg);
int irq_enable(unsigned int irq);
int irq_disable(unsigned int irq);
void irq_dispatch(unsigned int irq);
void irq_eoi(unsigned int irq);

#endif
