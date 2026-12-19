/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch application processes (ui / net / monitor) started by the
 * kernel process runtime through symbol entries.
 */

#include "kernel.h"

#include "cpu.h"
#include "serial.h"
#include "wlan.h"
#include "timer.h"
#include "watch_app.h"
#include "watch_shell.h"

static unsigned char s_ui_stack[16384] __attribute__((aligned(16)));
static unsigned char s_net_stack[8192] __attribute__((aligned(16)));
static unsigned char s_monitor_stack[8192] __attribute__((aligned(16)));
static unsigned char s_shell_stack[8192] __attribute__((aligned(16)));

static void log_spawn(const char *name, int pid) {
    serial_puts("[watch] proc spawn ");
    serial_puts(name);
    serial_puts(" pid=");
    serial_putu((unsigned long long)pid);
    serial_puts("\n");
}

static void watch_ui_proc(void *arg) {
    (void)arg;
    serial_puts("[watch] proc ui online\n");
    unsigned long long last = timer_ticks();
    unsigned int hz = timer_freq();
    for (;;) {
        unsigned long long now = timer_ticks();
        if (now != last) {
            unsigned int delta = (unsigned int)(now - last);
            last = now;
            unsigned int ms = hz ? (delta * 1000U) / hz : delta;
            if (ms == 0) {
                ms = 1;
            }
            watch_app_tick(ms);
        }
        watch_app_poll();
        cpu_wfi();
    }
}

static void watch_net_proc(void *arg) {
    (void)arg;
    serial_puts("[watch] proc net online\n");
    for (;;) {
        wlan_poll();
        cpu_wfi();
    }
}

static void watch_monitor_proc(void *arg) {
    (void)arg;
    serial_puts("[watch] proc monitor online\n");
    for (;;) {
        cpu_wfi();
    }
}

int oa_app_start(void) {
    int created = 0;
    int pid = oa_process_spawn("ui", watch_ui_proc, 0, s_ui_stack,
                               sizeof(s_ui_stack));
    if (pid > 0) {
        log_spawn("ui", pid);
        created++;
    }
    pid = oa_process_spawn("net", watch_net_proc, 0, s_net_stack,
                           sizeof(s_net_stack));
    if (pid > 0) {
        log_spawn("net", pid);
        created++;
    }
    pid = oa_process_spawn("monitor", watch_monitor_proc, 0,
                           s_monitor_stack, sizeof(s_monitor_stack));
    if (pid > 0) {
        log_spawn("monitor", pid);
        created++;
    }
    pid = oa_process_spawn("shell", watch_shell_entry, 0, s_shell_stack,
                           sizeof(s_shell_stack));
    if (pid > 0) {
        log_spawn("shell", pid);
        created++;
    }
    if (created == 0) {
        serial_puts("[watch] proc spawn failed\n");
        return -1;
    }
    return 0;
}
