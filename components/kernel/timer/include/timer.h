/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_TIMER_H
#define OA_TIMER_H

typedef void (*oa_timer_handler_t)(void *arg);

#define OA_TIMER_EINVAL (-22)
#define OA_TIMER_EBUSY (-16)

int timer_init(unsigned int hz);
int timer_start(void);
int timer_stop(void);
unsigned int timer_freq(void);
unsigned long long timer_ticks(void);
int timer_set_handler(oa_timer_handler_t handler, void *arg);
int timer_add_handler(oa_timer_handler_t handler, void *arg);
int timer_remove_handler(oa_timer_handler_t handler, void *arg);
void timer_tick(void);

/* Optional hardware backend selected by the profile (PPI/timer driver). */
int timer_init_with_irq(unsigned int irq);
int timer_backend_init(void);

#endif
