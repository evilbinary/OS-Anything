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

#define TIMER_IRQ_DEFAULT 30

static unsigned int g_timer_irq = TIMER_IRQ_DEFAULT;
static int g_timer_virtual;

int timer_init_with_irq(unsigned int irq) {
    if (irq) {
        g_timer_irq = irq;
    }
    /* GIC INTID 27 = virtual timer PPI 11 (Pi5 uses CNTV). */
    g_timer_virtual = g_timer_irq == 27;
    return timer_backend_init();
}

static void set_interval(unsigned int hz) {
    unsigned long long value = cpu_counter_freq() / (unsigned long long)hz;
    if (g_timer_virtual) {
        __asm__ volatile("msr cntv_tval_el0, %0" :: "r"(value));
        __asm__ volatile("msr cntv_ctl_el0, %0" :: "r"(1ULL));
    } else {
        __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(value));
        __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1ULL));
    }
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
    unsigned int irq = g_timer_irq;
    if (irq_register(irq, timer_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(irq) != 0) {
        return -1;
    }
    set_interval(hz);
    return 0;
}
