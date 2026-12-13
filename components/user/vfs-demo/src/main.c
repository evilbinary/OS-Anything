/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "libuser.h"

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;

    long fd = oa_open("/hello.txt", 0, 0);
    if (fd < 0) {
        oa_puts("vfs-demo: open failed\n");
        return 1;
    }

    char buf[64];
    long n = oa_read(fd, buf, sizeof(buf) - 1);
    long rc = oa_close(fd);
    if (n < 0 || rc < 0) {
        oa_puts("vfs-demo: read/close failed\n");
        return 1;
    }

    buf[n] = 0;
    oa_puts(buf);
    return 0;
}
