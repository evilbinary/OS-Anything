/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "timer.h"

static unsigned int g_freq;
static unsigned long long g_ticks;
static int g_running;
#define OA_TIMER_MAX_HANDLERS 8

typedef struct {
    oa_timer_handler_t fn;
    void *arg;
} oa_timer_entry_t;

static oa_timer_handler_t g_handler;
static void *g_arg;
static oa_timer_entry_t g_handlers[OA_TIMER_MAX_HANDLERS];

int timer_init(unsigned int hz) {
    if (hz == 0) {
        return OA_TIMER_EINVAL;
    }
    if (g_running) {
        return OA_TIMER_EBUSY;
    }
    g_freq = hz;
    g_ticks = 0;
    g_handler = 0;
    g_arg = 0;
    for (int i = 0; i < OA_TIMER_MAX_HANDLERS; i++) {
        g_handlers[i].fn = 0;
        g_handlers[i].arg = 0;
    }
    return 0;
}

int timer_start(void) {
    if (g_freq == 0) {
        return OA_TIMER_EINVAL;
    }
    g_running = 1;
    return 0;
}

int timer_stop(void) {
    g_running = 0;
    return 0;
}

unsigned int timer_freq(void) {
    return g_freq;
}

unsigned long long timer_ticks(void) {
    return g_ticks;
}

int timer_set_handler(oa_timer_handler_t handler, void *arg) {
    g_handler = handler;
    g_arg = arg;
    return 0;
}

int timer_add_handler(oa_timer_handler_t handler, void *arg) {
    if (!handler) {
        return OA_TIMER_EINVAL;
    }
    for (int i = 0; i < OA_TIMER_MAX_HANDLERS; i++) {
        if (g_handlers[i].fn == handler && g_handlers[i].arg == arg) {
            return 0;
        }
    }
    for (int i = 0; i < OA_TIMER_MAX_HANDLERS; i++) {
        if (!g_handlers[i].fn) {
            g_handlers[i].fn = handler;
            g_handlers[i].arg = arg;
            return 0;
        }
    }
    return OA_TIMER_EBUSY;
}

int timer_remove_handler(oa_timer_handler_t handler, void *arg) {
    if (!handler) {
        return OA_TIMER_EINVAL;
    }
    for (int i = 0; i < OA_TIMER_MAX_HANDLERS; i++) {
        if (g_handlers[i].fn == handler && g_handlers[i].arg == arg) {
            g_handlers[i].fn = 0;
            g_handlers[i].arg = 0;
            return 0;
        }
    }
    return OA_TIMER_EINVAL;
}

void timer_tick(void) {
    if (!g_running) {
        return;
    }
    g_ticks++;
    if (g_handler) {
        g_handler(g_arg);
    }
    for (int i = 0; i < OA_TIMER_MAX_HANDLERS; i++) {
        if (g_handlers[i].fn) {
            g_handlers[i].fn(g_handlers[i].arg);
        }
    }
}


