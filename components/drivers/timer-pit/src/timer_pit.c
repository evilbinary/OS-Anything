/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Intel 8254 PIT channel 0 periodic timer (x86-64 QEMU q35).
 * PIT runs at 1193182 Hz; we program it 25x faster than timer_freq() and
 * divide interrupts down so even low tick rates (4 Hz) fit the 16-bit divisor.
 */

#include "timer.h"
#include "irq.h"
#include "cpu.h"

#define PIT_CHANNEL0 0x40
#define PIT_COMMAND 0x43
#define PIT_FREQ 1193182U
#define PIT_DIVIDER 25U
#define TIMER_IRQ_DEFAULT 0U
#define PIT_CMD_CH0_RATE_GEN 0x34

static unsigned int g_irq = TIMER_IRQ_DEFAULT;
static unsigned int g_period = PIT_DIVIDER;
static unsigned int g_counter;

static inline void outb(unsigned short port, unsigned char value) {
    __asm__ volatile("outb %0, %1" :: "a"(value), "Nd"(port));
}

static void timer_pit_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    g_counter++;
    if (g_counter >= g_period) {
        g_counter = 0;
        timer_tick();
    }
}

static int timer_pit_start(unsigned int hz) {
    if (hz == 0 || hz > 40000U) {
        return -22;
    }
    unsigned int hw_hz = hz * PIT_DIVIDER;
    unsigned int divisor = PIT_FREQ / hw_hz;
    if (divisor < 2U) {
        divisor = 2U;
    }
    if (divisor > 65535U) {
        divisor = 65535U;
    }
    g_period = PIT_DIVIDER;
    g_counter = 0;
    outb(PIT_COMMAND, PIT_CMD_CH0_RATE_GEN);
    outb(PIT_CHANNEL0, (unsigned char)(divisor & 0xFFU));
    outb(PIT_CHANNEL0, (unsigned char)((divisor >> 8) & 0xFFU));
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
    if (irq_register(g_irq, timer_pit_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(g_irq) != 0) {
        return -1;
    }
    return timer_pit_start(timer_freq());
}
