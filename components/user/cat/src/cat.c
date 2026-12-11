/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "userlib.h"

static void write_all(const char *buf, unsigned long len) {
    while (len > 0) {
        long n = oa_write(1, buf, len);
        if (n == -11) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        buf += n;
        len -= (unsigned long)n;
    }
}

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    char buf[128];
    for (;;) {
        long n = oa_read(0, buf, sizeof(buf));
        if (n == -11) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        write_all(buf, (unsigned long)n);
    }
    return 0;
}
