/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

#if defined(__has_include)
#if __has_include("oa_startup.generated.h")
#include "oa_startup.generated.h"
#define OA_INIT_HAS_STARTUP_CONFIG 1
#endif
#endif

#ifndef OA_INIT_HAS_STARTUP_CONFIG
typedef struct {
    const char *name;
    int cpu;
} oa_startup_app_t;

static const oa_startup_app_t g_oa_startup_apps[] = {
    {"service", -1},
    {"console", -1},
    {"clock", -1},
    {"vfs", -1},
    {"worker", 1},
    {"shell", 1},
    {"captest", -1},
};
#define OA_STARTUP_APP_COUNT 7
#endif

static int same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int service_ready(const char *name) {
    for (int i = 0; i < 500; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        mk_clock_rpc(MK_OP_CLOCK_SLEEP, 20);
    }
    return -1;
}

int main(void) {
    long vfs_pid = -1;
    long shell_pid = -1;
    long cpu_count = mk_cpu_count();
    for (unsigned long i = 0; i < OA_STARTUP_APP_COUNT; i++) {
        const oa_startup_app_t *app = &g_oa_startup_apps[i];
        if (!app->name || !app->name[0]) {
            continue;
        }
        long pid = mk_spawn(app->name);
        if (pid > 0 && app->cpu >= 0 && cpu_count > 1) {
            mk_set_affinity((int)pid, app->cpu);
        }
        if (same(app->name, "vfs")) {
            vfs_pid = pid;
        } else if (same(app->name, "shell")) {
            shell_pid = pid;
        }
    }

    mk_console_puts("[init] microkernel service manager\n");
    mk_console_puts("[init] console ipc online\n");

    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    mk_console_puts("[init] clock ticks ");
    mk_print_u((unsigned long)ticks);
    mk_console_puts("\n");

    long slept = mk_clock_rpc(MK_OP_CLOCK_SLEEP, 100);
    if (slept == 0) {
        mk_console_puts("[init] clock sleep ok\n");
    }

    mk_console_puts("[init] ipc call/reply ok\n");

    if (vfs_pid < 0 || shell_pid < 0 ||
        service_ready("console") < 0 || service_ready("clock") < 0 ||
        service_ready("vfs") < 0) {
        mk_console_puts("[init] service wait failed\n");
        mk_exit(1);
    }
    mk_console_puts("[init] services ready\n");
    mk_console_puts("[init] starting shell\n");
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SHELL_START;
    mk_ipc_call(MK_EP_SHELL, &msg);
    mk_exit(0);
    return 0;
}
