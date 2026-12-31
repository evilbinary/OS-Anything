/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly timer: ticks are derived from the host monotonic clock so
 * busy-waiting user programs (sleep/poll) observe time advancing while the
 * cooperative wasm scheduler runs them.
 */

#include "timer.h"

extern unsigned long long oa_host_clock_ms(void)
    __attribute__((import_module("oa"), import_name("clock_ms")));

static unsigned int g_freq;
static int g_running;
static oa_timer_handler_t g_handler;
static void *g_arg;
static unsigned long long g_start_ms;
static unsigned long long g_base_ticks;

int timer_init(unsigned int hz) {
    if (hz == 0) {
        return OA_TIMER_EINVAL;
    }
    if (g_running) {
        return OA_TIMER_EBUSY;
    }
    g_freq = hz;
    g_running = 0;
    g_handler = 0;
    g_arg = 0;
    g_start_ms = oa_host_clock_ms();
    g_base_ticks = 0;
    return 0;
}

int timer_start(void) {
    if (g_freq == 0) {
        return OA_TIMER_EINVAL;
    }
    g_start_ms = oa_host_clock_ms();
    g_base_ticks = 0;
    g_running = 1;
    return 0;
}

int timer_stop(void) {
    if (g_running) {
        g_base_ticks = timer_ticks();
    }
    g_running = 0;
    return 0;
}

unsigned int timer_freq(void) {
    return g_freq;
}

unsigned long long timer_ticks(void) {
    if (!g_running || g_freq == 0) {
        return g_base_ticks;
    }
    unsigned long long elapsed = oa_host_clock_ms() - g_start_ms;
    return g_base_ticks + (elapsed * (unsigned long long)g_freq) / 1000ULL;
}

int timer_set_handler(oa_timer_handler_t handler, void *arg) {
    g_handler = handler;
    g_arg = arg;
    return 0;
}

void timer_tick(void) {
    if (g_handler) {
        g_handler(g_arg);
    }
}

int timer_init_with_irq(unsigned int irq) {
    (void)irq;
    return 0;
}

int timer_backend_init(void) {
    return 0;
}
