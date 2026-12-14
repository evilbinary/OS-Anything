/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 */

#include "fs.h"
#include "mk.h"

int main(void) {
    long fd = fs_open("/hello.txt", FS_O_RDONLY);
    if (fd >= 0) {
        char buf[8];
        (void)fs_read(fd, buf, sizeof(buf));
    }
    mk_console_puts("[leak] exit with fd open\n");
    mk_exit(0);
    return 0;
}
