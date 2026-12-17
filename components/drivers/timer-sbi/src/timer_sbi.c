/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * RISC-V SBI TIME extension periodic timer (QEMU virt / OpenSBI).
 */

#include "timer.h"
#include "irq.h"
#include "cpu.h"

#define SBI_EID_TIME 0x54494D45UL
#define SBI_FID_SET_TIMER 0UL
#define TIMER_HZ_DEFAULT 10000000UL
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

static int sbi_set_timer(unsigned long long stime) {
    register unsigned long a0 __asm__("a0") = (unsigned long)stime;
    register unsigned long a6 __asm__("a6") = SBI_FID_SET_TIMER;
    register unsigned long a7 __asm__("a7") = SBI_EID_TIME;
    __asm__ volatile("ecall"
                     : "+r"(a0)
                     : "r"(a6), "r"(a7)
                     : "memory");
    return (int)a0;
}

static unsigned long long read_time(void) {
    unsigned long long value;
    __asm__ volatile("rdtime %0" : "=r"(value));
    return value;
}

static int timer_sbi_arm(void) {
    return sbi_set_timer(read_time() + (unsigned long long)g_interval);
}

static void timer_sbi_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    (void)timer_sbi_arm();
    timer_tick();
}

static int timer_sbi_start(unsigned int hz) {
    if (hz == 0) {
        return -22;
    }
    unsigned int interval = div_u32(TIMER_HZ_DEFAULT, hz);
    g_interval = interval ? interval : 1U;
    return timer_sbi_arm();
}

int timer_init_with_irq(unsigned int irq) {
    g_irq = irq;
    return timer_backend_init();
}

int timer_backend_init(void) {
    if (timer_freq() == 0) {
        return -22;
    }
    if (irq_register(g_irq, timer_sbi_irq, 0) != 0) {
        return -1;
    }
    if (irq_enable(g_irq) != 0) {
        return -1;
    }
    return timer_sbi_start(timer_freq());
}
