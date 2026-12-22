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
#include "fs.h"
#include "fs_bulk.h"
#include "libuser.h"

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

/* Stage the embedded test image in the ramfs so execve("/tmp/init.elf")
 * can be exercised by the microkernel test process. */
static void seed_init_elf(void) {
    long size = mk_app_image("musl-posix-test", 0, 0);
    if (size <= 0) {
        return;
    }
    long buf = mk_mmap(0, size, OA_PROT_READ | OA_PROT_WRITE, 0, -1, 0);
    if (buf <= 0) {
        return;
    }
    if (mk_app_image("musl-posix-test", (void *)buf, (unsigned long)size) !=
        size) {
        (void)mk_munmap(buf, size);
        return;
    }
    long fd =
        fs_open("/tmp/init.elf", FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY);
    if (fd >= 0) {
        (void)fs_bulk_write((int)fd, (const void *)buf,
                            (unsigned long)size);
        (void)fs_close((int)fd);
    }
    (void)mk_munmap(buf, size);
}

int main(void) {
    if (mk_spawn("service") <= 0 || mk_spawn("console") <= 0 ||
        wait_service("console") < 0) {
        mk_console_puts("[musl-posix-init] service wait failed\n");
        mk_exit(1);
    }
    if (mk_spawn("clock") <= 0 || wait_service("clock") < 0) {
        mk_console_puts("[musl-posix-init] service wait failed\n");
        mk_exit(1);
    }
    if (mk_spawn("vfs") <= 0 || wait_service("vfs") < 0) {
        mk_console_puts("[musl-posix-init] service wait failed\n");
        mk_exit(1);
    }
    seed_init_elf();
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
