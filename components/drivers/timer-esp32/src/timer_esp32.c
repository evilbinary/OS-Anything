/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32 / ESP32-C3 TIMG0 timer driver.
 * Configures TIMG0 T0 as a periodic interrupt source and feeds timer_tick().
 */

#include "timer.h"
#include "irq.h"
#include "cpu.h"

#if defined(__XTENSA__)
#define TIMG_BASE 0x3ff5f000UL
#define TIMG_INT_ENA 0x98U
#define TIMG_INT_CLR 0xa4U
#define TIMG_T0_LEVEL_INT (1U << 11)
#elif defined(__riscv) && __riscv_xlen == 32
#define TIMG_BASE 0x6001f000UL
#define TIMG_INT_ENA 0x70U
#define TIMG_INT_CLR 0x7cU
#define TIMG_T0_LEVEL_INT 0U
#else
#error "timer-esp32 requires Xtensa ESP32 or RISC-V 32 ESP32-C3"
#endif

#define TIMG_T0CONFIG 0x00U
#define TIMG_T0ALARMLO 0x10U
#define TIMG_T0ALARMHI 0x14U
#define TIMG_T0LOADLO 0x18U
#define TIMG_T0LOADHI 0x1cU
#define TIMG_T0LOAD 0x20U

#define TIMG_T0CONFIG_EN (1U << 31)
#define TIMG_T0CONFIG_INCREASE (1U << 30)
#define TIMG_T0CONFIG_AUTORELOAD (1U << 29)
#define TIMG_T0CONFIG_ALARM_EN (1U << 10)
#define TIMG_DIVIDER 8000U
#define TIMG_COUNTER_HZ 10000U

#define TIMER_IRQ_DEFAULT 1U

static unsigned int g_timer_irq = TIMER_IRQ_DEFAULT;
static unsigned int g_period_ticks = 1U;

static inline void timg_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(TIMG_BASE + off) = value;
}

static inline unsigned int timg_rd(unsigned int off) {
    return *(volatile unsigned int *)(TIMG_BASE + off);
}

static void timg_program(unsigned int period) {
    unsigned int config = TIMG_T0CONFIG_EN | TIMG_T0CONFIG_INCREASE |
                         TIMG_T0CONFIG_AUTORELOAD | TIMG_T0_LEVEL_INT |
                         (TIMG_DIVIDER << 13) | TIMG_T0CONFIG_ALARM_EN;

    timg_wr(TIMG_T0CONFIG, TIMG_DIVIDER << 13);
    timg_wr(TIMG_T0ALARMLO, period);
    timg_wr(TIMG_T0ALARMHI, 0);
    timg_wr(TIMG_T0LOADLO, 0);
    timg_wr(TIMG_T0LOADHI, 0);
    /* Any write reloads the counter; TIMG_T0_LOAD is write-triggered. */
    timg_wr(TIMG_T0LOAD, 1U);
    timg_wr(TIMG_T0CONFIG, config);
    (void)timg_rd(TIMG_T0CONFIG);
}

static void timer_irq_handler(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    timg_wr(TIMG_INT_CLR, 1U);
    timg_program(g_period_ticks);
    timer_tick();
}

int timer_init_with_irq(unsigned int irq) {
    if (irq) {
        g_timer_irq = irq;
    }
    return timer_backend_init();
}

int timer_backend_init(void) {
    unsigned int hz = timer_freq();
    if (hz == 0) {
        return -22;
    }
    unsigned int period = TIMG_COUNTER_HZ / hz;
    if (period == 0) {
        period = 1;
    }
    if (irq_register(g_timer_irq, timer_irq_handler, 0) != 0) {
        return -1;
    }
    if (irq_enable(g_timer_irq) != 0) {
        return -1;
    }
    g_period_ticks = period;
    timg_wr(TIMG_INT_CLR, 1U);
    timg_wr(TIMG_INT_ENA, 1U);
    timg_program(period);
    return 0;
}
