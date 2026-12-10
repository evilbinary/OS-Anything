/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "sched.h"
#include "timer.h"
#include "context.h"
#include "uart.h"

#define OA_TASKS 2
#define OA_STACK_SIZE 8192
#define OA_TICKS 8

static unsigned char g_stacks[OA_TASKS][OA_STACK_SIZE] __attribute__((aligned(16)));
static oa_task_t g_tasks[OA_TASKS];
static oa_context_t g_contexts[OA_TASKS];
static oa_context_t g_sched_ctx;
static volatile int g_need_switch;
static unsigned long long g_last_count;
static int g_current = -1;

static int timer_due(void) {
    unsigned long long now;
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(now));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq == 0) {
        return 0;
    }
    if (g_last_count == 0) {
        g_last_count = now;
        return 0;
    }
    if (now - g_last_count >= freq / 4) {
        g_last_count = now;
        return 1;
    }
    return 0;
}

static void on_tick(void *arg) {
    (void)arg;
    g_need_switch = 1;
}

static void task_entry(void *arg) {
    int id = (int)(unsigned long)arg;
    for (;;) {
        uart_puts(id == 0 ? "[A] tick " : "[B] tick ");
        uart_putu(timer_ticks());
        uart_putc('\n');
        context_switch(g_sched_ctx);
    }
}

static void schedule(void) {
    sched_on_tick((int)timer_ticks(), g_current);
    int next = sched_pick_next((int)timer_ticks(), g_current);
    if (next < 0) {
        return;
    }
    g_current = next;
    uart_puts("[sched] -> ");
    uart_puts(next == 0 ? "A\n" : "B\n");
    context_switch(g_contexts[next]);
}

void kernel_main(void) {
    uart_init();
    uart_puts("[oa] arm64 virt kernel\n");

    if (context_init() != 0) {
        uart_puts("[oa] context_init failed\n");
        for (;;) {
            __asm__ volatile("wfi");
        }
    }
    g_sched_ctx = context_current();

    for (int i = 0; i < OA_TASKS; i++) {
        g_tasks[i].id = i;
        g_tasks[i].arrival = 0;
        g_tasks[i].work = 1;
        g_tasks[i].remaining = 1000000;
        g_tasks[i].started = 0;
        g_tasks[i].first_run = 0;
        g_tasks[i].completion = 0;
        if (context_create(task_entry, (void *)(unsigned long)i,
                           g_stacks[i], sizeof(g_stacks[i]), 0,
                           &g_contexts[i]) != 0) {
            uart_puts("[oa] context_create failed\n");
            for (;;) {
                __asm__ volatile("wfi");
            }
        }
    }

    sched_init(g_tasks, OA_TASKS);
    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();
    uart_puts("[oa] timer 4 Hz, scheduling A/B\n");

    for (;;) {
        if (timer_due()) {
            timer_tick();
        }
        if (g_need_switch) {
            g_need_switch = 0;
            if (timer_ticks() >= OA_TICKS) {
                uart_puts("[oa] done\n");
                for (;;) {
                    __asm__ volatile("wfi");
                }
            }
            schedule();
        }
    }
}
