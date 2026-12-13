/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "libuser.h"

int main(int argc, char **argv, char **envp) {
    (void)envp;
    oa_puts("sleep cpu ");
    oa_put_num(oa_getcpu());
    oa_puts("\n");
    long ticks = 1;
    if (argc > 1) {
        ticks = 0;
        for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) {
            ticks = ticks * 10 + (*p - '0');
        }
        if (ticks <= 0) {
            ticks = 1;
        }
    }
    unsigned long last = (unsigned long)oa_syscall(6, 0);
    while (ticks > 0) {
        unsigned long now = (unsigned long)oa_syscall(6, 0);
        if (now != last) {
            last = now;
            ticks--;
        }
    }
    return 0;
}
