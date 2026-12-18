/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Service lifecycle regression: stop/start clock, vfs and console services,
 * then reuse them through a fresh service-issued endpoint capability.
 */

#include "fs.h"
#include "mk.h"

static int wait_service(const char *name) {
    for (int i = 0; i < 2000000; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep > 0;
        }
        mk_yield();
    }
    return 0;
}

static int restart_service(const char *name) {
    if (mk_service_stop(name) != 0) {
        return 0;
    }
    long pid = mk_service_start(name);
    if (pid <= 0) {
        return 0;
    }
    return wait_service(name);
}

int main(void) {
    mk_console_puts("[svctest] start\n");

    int clock_ok = restart_service("clock");
    if (clock_ok) {
        clock_ok = mk_clock_rpc(MK_OP_CLOCK_GET, 0) >= 0;
    }

    int vfs_ok = restart_service("vfs");
    if (vfs_ok) {
        long fd = fs_open("/hello.txt", FS_O_RDONLY);
        vfs_ok = fd >= 0;
        if (fd >= 0) {
            fs_close(fd);
        }
    }

    service_cap_handle_t block_cap;
    int block_rc = oa_service_cap_request("block", 1, 0, &block_cap);
    mk_console_puts(block_rc < 0 ? "[svctest] block denied\n"
                                : "[svctest] block allowed\n");

    int console_ok = restart_service("console");
    mk_console_puts(clock_ok ? "[svctest] clock ok\n"
                             : "[svctest] clock failed\n");
    mk_console_puts(vfs_ok ? "[svctest] vfs ok\n"
                           : "[svctest] vfs failed\n");
    mk_console_puts(console_ok ? "[svctest] console ok\n"
                               : "[svctest] console failed\n");
    mk_exit(0);
    return 0;
}
