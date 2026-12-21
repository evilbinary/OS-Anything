/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Thread scheduler demo: spawns three detached kernel threads through
 * thread.v1 and relies on kernel-pro + sched-thread.v1 to rotate them on
 * each timer tick.  Each thread prints two rounds and exits.
 */

#include "kernel.h"
#include "thread.h"
#include "serial.h"
#include "timer.h"
#include "cpu.h"

#define OA_THREAD_DEMO_COUNT 3
#define OA_THREAD_DEMO_ROUNDS 2
#define OA_THREAD_DEMO_STACK_SIZE 4096
#define OA_THREAD_DEMO_TGID 1

typedef struct {
    const char *name;
    int rounds;
} thread_demo_arg_t;

static thread_demo_arg_t g_args[OA_THREAD_DEMO_COUNT] = {
    {"A", OA_THREAD_DEMO_ROUNDS},
    {"B", OA_THREAD_DEMO_ROUNDS},
    {"C", OA_THREAD_DEMO_ROUNDS},
};

static unsigned char g_stacks[OA_THREAD_DEMO_COUNT][OA_THREAD_DEMO_STACK_SIZE]
    __attribute__((aligned(16)));

static void thread_demo_main(void *arg) {
    thread_demo_arg_t *info = (thread_demo_arg_t *)arg;
    for (int round = 0; round < info->rounds; round++) {
        serial_puts("[thread] ");
        serial_puts(info->name);
        serial_puts(" round ");
        serial_putu((unsigned long long)(round + 1));
        serial_puts(" tid=");
        serial_putu((unsigned long long)(long long)thread_current());
        serial_puts("\n");

        unsigned long long start = timer_ticks();
        while (timer_ticks() == start) {
            cpu_wfi();
        }
    }
    (void)thread_exit(thread_current(), 0);
    for (;;) {
        cpu_wfi();
    }
}

int oa_app_start(void) {
    int created = 0;
    for (int i = 0; i < OA_THREAD_DEMO_COUNT; i++) {
        oa_tid_t tid = thread_create_user(
            OA_THREAD_DEMO_TGID,
            thread_demo_main,
            &g_args[i],
            g_stacks[i] + sizeof(g_stacks[i]),
            0,
            OA_THREAD_FLAG_USER | OA_THREAD_FLAG_DETACHED);
        if (tid <= 0) {
            serial_puts("[thread] spawn ");
            serial_puts(g_args[i].name);
            serial_puts(" failed\n");
            continue;
        }
        (void)thread_set_name(tid, g_args[i].name);
        serial_puts("[thread] spawn ");
        serial_puts(g_args[i].name);
        serial_puts(" tid=");
        serial_putu((unsigned long long)(long long)tid);
        serial_puts("\n");
        created++;
    }
    if (created != OA_THREAD_DEMO_COUNT) {
        serial_puts("[thread] spawn incomplete\n");
        return -1;
    }
    return 0;
}
