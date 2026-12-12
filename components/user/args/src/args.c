/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "userlib.h"

int main(int argc, char **argv, char **envp) {
    oa_puts("argc ");
    oa_put_num(argc);
    oa_puts("\n");
    for (int i = 0; i < argc; i++) {
        oa_puts("argv[");
        oa_put_num(i);
        oa_puts("] ");
        oa_puts(argv[i]);
        oa_puts("\n");
    }
    if (envp) {
        for (int i = 0; envp[i]; i++) {
            oa_puts("env ");
            oa_puts(envp[i]);
            oa_puts("\n");
        }
    }
    if (argc > 1 && oa_str_eq(argv[1], "stderr")) {
        oa_write(2, "args stderr line\n", 17);
    }
    return 0;
}
