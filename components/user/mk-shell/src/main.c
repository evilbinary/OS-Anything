/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

static int same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static unsigned long parse_u(const char *s) {
    unsigned long value = 0;
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (unsigned long)(*s - '0');
        s++;
    }
    if (value > 10000) {
        value = 10000;
    }
    return value;
}

static void cmd_help(void) {
    mk_console_puts(
        "[shell] commands: help, echo, ticks, cpu, sleep, ps, spawn, exit\n");
}

static void cmd_cpu(void) {
    mk_console_puts("[shell] cpu: ");
    mk_print_u((unsigned long)mk_getcpu());
    mk_console_puts("\n");
}

static void cmd_spawn(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: spawn hello|worker\n");
        return;
    }
    long pid = mk_spawn(arg);
    mk_console_puts("[shell] spawn ");
    mk_console_puts(arg);
    mk_console_puts(" pid=");
    mk_print_u((unsigned long)pid);
    mk_console_puts("\n");
}

static void cmd_ticks(void) {
    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    if (ticks < 0) {
        mk_console_puts("[shell] clock error\n");
        return;
    }
    mk_console_puts("[shell] ticks: ");
    mk_print_u((unsigned long)ticks);
    mk_console_puts("\n");
}

static void cmd_ps(void) {
    char buf[256];
    long n = mk_task_info(buf, sizeof(buf));
    if (n <= 0) {
        mk_console_puts("[shell] ps error\n");
        return;
    }
    mk_console_puts("[shell] ps:\n");
    mk_console_write(buf, (unsigned long)n);
}

static void cmd_sleep(const char *arg) {
    unsigned long ms = parse_u(arg);
    mk_console_puts("[shell] sleep ");
    mk_print_u(ms);
    mk_console_puts(" ms\n");
    mk_clock_rpc(MK_OP_CLOCK_SLEEP, ms);
    mk_console_puts("[shell] sleep ok\n");
}

int main(void) {
    mk_msg_t start;
    if (mk_ipc_recv(MK_EP_SHELL, &start) < 0) {
        mk_exit(1);
    }
    mk_ipc_reply(&start);
    mk_clock_rpc(MK_OP_CLOCK_SLEEP, 50);

    mk_console_puts("[shell] microkernel shell\n");
    cmd_help();
    mk_console_puts("[shell] echo: microkernel shell\n");
    cmd_ticks();
    cmd_ps();
    mk_console_puts("[shell] ready\n");

    for (;;) {
        mk_console_puts("oa> ");
        char line[40];
        long n = mk_console_readline(line, sizeof(line) - 1);
        if (n < 0) {
            break;
        }
        line[n] = 0;

        char *p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        char *cmd = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
        }
        char *arg = p;
        if (!*cmd) {
            continue;
        }

        if (same(cmd, "help")) {
            cmd_help();
        } else if (same(cmd, "echo")) {
            mk_console_puts("[shell] echo: ");
            mk_console_puts(arg);
            mk_console_puts("\n");
        } else if (same(cmd, "ticks")) {
            cmd_ticks();
        } else if (same(cmd, "cpu")) {
            cmd_cpu();
        } else if (same(cmd, "sleep")) {
            cmd_sleep(arg);
        } else if (same(cmd, "ps")) {
            cmd_ps();
        } else if (same(cmd, "spawn")) {
            cmd_spawn(arg);
        } else if (same(cmd, "exit")) {
            mk_console_puts("[shell] bye\n");
            mk_exit(0);
        } else {
            mk_console_puts("[shell] unknown: ");
            mk_console_puts(cmd);
            mk_console_puts("\n");
        }
    }
    mk_exit(0);
    return 0;
}
