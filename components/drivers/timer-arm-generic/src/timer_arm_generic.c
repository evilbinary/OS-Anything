/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "timer.h"
#include "irq.h"
#include "cpu.h"
#include "timer_arm_generic.h"

#define TIMER_IRQ 30

static void set_interval(unsigned int hz) {
    unsigned long long value = cpu_counter_freq() / (unsigned long long)hz;
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(value));
    __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1ULL));
    cpu_barrier();
}

static void timer_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    timer_tick();
    set_interval(timer_freq());
}

int timer_backend_init(void) {
    return timer_arm_generic_init();
}

int timer_arm_generic_init(void) {
    unsigned int hz = timer_freq();
    if (hz == 0) {
        return -22;
    }
    if (irq_register(TIMER_IRQ, timer_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(TIMER_IRQ) != 0) {
        return -1;
    }
    set_interval(hz);
    return 0;
}
