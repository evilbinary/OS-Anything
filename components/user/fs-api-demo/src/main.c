/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Direct fs.v1 smoke test.  Runs in the unikernel image and shares the same
 * services/vfs ramfs as the oa_* API.
 */

#include "fs.h"
#include "libuser.h"

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;

    char buf[64];
    long fd = fs_open("/hello.txt", FS_O_RDONLY);
    if (fd < 0) {
        oa_puts("fs-api: open failed\n");
        return 1;
    }
    long n = fs_read(fd, buf, sizeof(buf) - 1);
    fs_close(fd);
    if (n <= 0) {
        oa_puts("fs-api: read failed\n");
        return 1;
    }
    buf[n] = 0;
    oa_puts("fs-api: ");
    oa_puts(buf);

    if (fs_mkdir("/fsdemo") < 0) {
        oa_puts("fs-api: mkdir failed\n");
        return 1;
    }
    fd = fs_open("/fsdemo/note.txt", FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY);
    if (fd < 0) {
        oa_puts("fs-api: create failed\n");
        return 1;
    }
    const char *text = "direct-fs";
    long wrote = fs_write(fd, text, 9);
    fs_close(fd);
    if (wrote != 9) {
        oa_puts("fs-api: write failed\n");
        return 1;
    }

    fs_dirent_t entry;
    if (fs_readdir("/fsdemo", 0, &entry) != 1) {
        oa_puts("fs-api: readdir failed\n");
        return 1;
    }
    oa_puts("fs-api: dirent ");
    oa_puts(entry.name);
    oa_puts("\n");

    if (fs_chdir("/fsdemo") != 0) {
        oa_puts("fs-api: chdir failed\n");
        return 1;
    }
    fd = fs_open("note.txt", FS_O_RDONLY);
    if (fd < 0) {
        oa_puts("fs-api: relative open failed\n");
        return 1;
    }
    fs_close(fd);

    oa_puts("fs-api: ok\n");
    return 0;
}
