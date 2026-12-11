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
    (void)envp;
    for (int i = 1; i < argc; i++) {
        if (i > 1) {
            oa_write(1, " ", 1);
        }
        write_all(argv[i], oa_strlen(argv[i]));
    }
    oa_write(1, "\n", 1);
    return 0;
}
