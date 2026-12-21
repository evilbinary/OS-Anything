/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Microkernel EL0 launcher for musl-posix-test.  The kernel starts the
 * embedded "init" image first, so this app spawns the service/console/clock/
 * vfs components, waits until the service registry reports them online, and
 * only then starts the POSIX/musl test process.
 */

#include "mk.h"

static int wait_service(const char *name) {
    for (int i = 0; i < 2000; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        mk_sleep_ticks(1);
    }
    return -1;
}

int main(void) {
    static const char *const services[] = {
        "service", "console", "clock", "vfs"
    };
    for (unsigned long i = 0; i < sizeof(services) / sizeof(services[0]); i++) {
        (void)mk_spawn(services[i]);
    }
    if (wait_service("console") < 0 || wait_service("clock") < 0 ||
        wait_service("vfs") < 0) {
        mk_console_puts("[musl-posix-init] service wait failed\n");
        mk_exit(1);
    }
    mk_console_puts("[musl-posix-init] services ready\n");
    long pid = mk_spawn("musl-posix-test");
    if (pid <= 0) {
        mk_console_puts("[musl-posix-init] test spawn failed\n");
        mk_exit(1);
    }
    mk_console_puts("[musl-posix-init] starting musl-posix-test\n");
    mk_exit(0);
    return 0;
}
