/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 uses the virtual timer interrupt (PPI 27, CNTVIRQ).  Keep this
 * separate from the QEMU profile's CNTP/PPI 30 driver.
 */

#include "timer_arm_generic.h"
#include "timer.h"
#include "irq.h"
#include "cpu.h"

#define TIMER_IRQ 27

static void set_interval(unsigned int hz) {
    unsigned long long freq = cpu_counter_freq();
    if (freq < 1000000ULL) {
        /* Some firmware leaves CNTFRQ_EL0 unset; RK3568's timer is 24 MHz. */
        freq = 24000000ULL;
    }
    unsigned long long value = freq / (unsigned long long)hz;
    if (value == 0) {
        value = 1;
    }
    __asm__ volatile("msr cntv_tval_el0, %0" :: "r"(value));
    __asm__ volatile("msr cntv_ctl_el0, %0" :: "r"(1ULL));
    cpu_barrier();
}

static void timer_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    timer_tick();
    set_interval(timer_freq());
}

int timer_init_with_irq(unsigned int irq) {
    (void)irq;
    return timer_backend_init();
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
