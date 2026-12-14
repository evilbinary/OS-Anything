/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_TIMER_ARM_GENERIC_H
#define OA_TIMER_ARM_GENERIC_H

int timer_init_with_irq(unsigned int irq);
int timer_arm_generic_init(void);

#endif
