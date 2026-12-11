/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "userlib.h"

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    oa_puts("fork before\n");
    long pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork failed\n");
        return 1;
    }
    if (pid == 0) {
        oa_puts("fork child\n");
        return 0;
    }
    oa_puts("fork parent\n");
    long code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork wait ");
    oa_put_num(code);
    oa_puts("\n");
    return 0;
}
