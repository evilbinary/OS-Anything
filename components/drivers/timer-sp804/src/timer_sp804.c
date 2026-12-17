/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARM SP804 dual timer (QEMU Versatile/PB timer0 at 0x101e2000).
 */

#include "timer.h"
#include "irq.h"

#define SP804_BASE 0x101E2000UL
#define SP804_LOAD 0x00U
#define SP804_CONTROL 0x08U
#define SP804_INTCLR 0x0CU
#define SP804_TIMER_CLOCK 1000000U
#define SP804_IRQ_DEFAULT 4U
#define SP804_CTRL_ENABLE (1U << 7)
#define SP804_CTRL_PERIODIC (1U << 6)
#define SP804_CTRL_INTEN (1U << 5)
#define SP804_CTRL_32BIT (1U << 1)

static unsigned int g_irq = SP804_IRQ_DEFAULT;

static inline unsigned int sp804_rd(unsigned int offset) {
    return *(volatile unsigned int *)(SP804_BASE + offset);
}

static inline void sp804_wr(unsigned int offset, unsigned int value) {
    *(volatile unsigned int *)(SP804_BASE + offset) = value;
}

static void timer_sp804_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    sp804_wr(SP804_INTCLR, 1U);
    timer_tick();
}

static int timer_sp804_start(unsigned int hz) {
    if (hz == 0) {
        return -22;
    }
    unsigned int reload = 0;
    unsigned int remaining = SP804_TIMER_CLOCK;
    while (remaining >= hz) {
        remaining -= hz;
        reload++;
    }
    if (reload < 2U) {
        reload = 2U;
    }
    sp804_wr(SP804_CONTROL, 0);
    sp804_wr(SP804_LOAD, reload);
    sp804_wr(SP804_INTCLR, 1U);
    sp804_wr(SP804_CONTROL,
             SP804_CTRL_ENABLE | SP804_CTRL_PERIODIC |
                 SP804_CTRL_INTEN | SP804_CTRL_32BIT);
    return 0;
}

int timer_init_with_irq(unsigned int irq) {
    if (irq) {
        g_irq = irq;
    }
    return timer_backend_init();
}

int timer_backend_init(void) {
    if (timer_freq() == 0) {
        return -22;
    }
    if (irq_register(g_irq, timer_sp804_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(g_irq) != 0) {
        return -1;
    }
    return timer_sp804_start(timer_freq());
}
