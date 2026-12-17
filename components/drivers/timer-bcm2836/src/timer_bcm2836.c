/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARMv7-A generic virtual timer (CNTV) for QEMU raspi2b / BCM2836.
 * The timer interrupt is routed to the core's IRQ line through
 * CORE0_TIMER_IRQCNTL bit 3 (CNTVIRQ) and acknowledged as IRQ 0 by
 * bcm2836-intc.
 */

#include "timer.h"
#include "irq.h"
#include "cpu.h"

#define CORE0_TIMER_IRQCNTL 0x40000040UL
#define TIMER_IRQ_DEFAULT 0U

static unsigned int g_irq = TIMER_IRQ_DEFAULT;
static unsigned int g_interval;

static unsigned int div_u32(unsigned int num, unsigned int den) {
    if (den == 0) {
        return 0;
    }
    unsigned int q = 0;
    unsigned int r = 0;
    for (int i = 31; i >= 0; i--) {
        r = (r << 1) | ((num >> i) & 1U);
        if (r >= den) {
            r -= den;
            q |= 1U << i;
        }
    }
    return q;
}

static unsigned int cntfrq_read(void) {
#if defined(__aarch64__)
    unsigned long long value;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return (unsigned int)value;
#else
    unsigned int value;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(value));
    return value;
#endif
}

static void cntv_tval_write(unsigned int value) {
#if defined(__aarch64__)
    unsigned long long v = (unsigned long long)value;
    __asm__ volatile("msr cntv_tval_el0, %0" :: "r"(v));
#else
    __asm__ volatile("mcr p15, 0, %0, c14, c3, 0" :: "r"(value));
#endif
}

static void cntv_ctl_write(unsigned int value) {
#if defined(__aarch64__)
    unsigned long long v = (unsigned long long)value;
    __asm__ volatile("msr cntv_ctl_el0, %0" :: "r"(v));
#else
    __asm__ volatile("mcr p15, 0, %0, c14, c3, 1" :: "r"(value));
#endif
}

static void timer_bcm2836_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    cntv_ctl_write(0);
    cntv_tval_write(g_interval);
    cntv_ctl_write(1);
    cpu_barrier();
    timer_tick();
}

static int timer_bcm2836_start(unsigned int hz) {
    if (hz == 0) {
        return -22;
    }
    unsigned int freq = cntfrq_read();
    if (freq == 0) {
        return -22;
    }
    g_interval = div_u32(freq, hz);
    if (g_interval == 0) {
        g_interval = 1;
    }
    cntv_ctl_write(0);
    cntv_tval_write(g_interval);
    cntv_ctl_write(1);
    cpu_barrier();
    return 0;
}

int timer_init_with_irq(unsigned int irq) {
    g_irq = irq;
    return timer_backend_init();
}

int timer_backend_init(void) {
    if (timer_freq() == 0) {
        return -22;
    }
    if (irq_register(g_irq, timer_bcm2836_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(g_irq) != 0) {
        return -1;
    }
    return timer_bcm2836_start(timer_freq());
}
