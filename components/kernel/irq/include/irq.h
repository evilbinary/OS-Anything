/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_IRQ_H
#define OA_IRQ_H

typedef void (*oa_irq_handler_t)(unsigned int irq, void *arg);
typedef void (*oa_irq_end_hook_t)(unsigned int irq, void *frame, void *arg);

int irq_init(void);
int irq_register(unsigned int irq, oa_irq_handler_t handler, void *arg);
int irq_enable(unsigned int irq);
int irq_disable(unsigned int irq);
void irq_dispatch(unsigned int irq);
void irq_dispatch_end(unsigned int irq, void *frame);
void irq_eoi(unsigned int irq);

/* Generic post-dispatch hook invoked after the kernel has selected the final
 * trap frame to restore (e.g. after rescheduling).  fn == NULL clears it. */
int irq_set_end_hook(oa_irq_end_hook_t fn, void *arg);

/* IRQ capability routing: a process may bind an IRQ it has a cap for to an
 * event bit; dispatch masks the IRQ and raises the event, and irq_rearm()
 * re-enables it when the owner waits again. */
void irq_set_event_hook(int (*fn)(int pid, unsigned long bits));
int irq_cap_grant(int pid, unsigned int irq);
int irq_cap_revoke(int pid, unsigned int irq);
int irq_attach(int pid, unsigned int irq, unsigned long event_bit);
int irq_detach(int pid, unsigned int irq);
int irq_rearm(int pid, unsigned long event_mask);
void irq_release(int pid);

#endif
