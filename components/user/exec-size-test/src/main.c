/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

/* Force the ELF file well past the old 2 MiB IPC exec buffer limit while
 * staying inside the EL0 extended code region. */
static const volatile unsigned char g_big_image[2500 * 1024] = {
    [0 ... 2500 * 1024 - 1] = 0x5a,
};

int main(int argc, char **argv) {
    unsigned char sample = g_big_image[0] ^ g_big_image[sizeof(g_big_image) - 1];
    if (argc > 1 && argv[1] != NULL && strcmp(argv[1], "--child") == 0) {
        printf("[exec-size-test] child ok size=%lu sample=%u\n",
               (unsigned long)sizeof(g_big_image), (unsigned int)sample);
        return sample == 0 ? 0 : 1;
    }
    printf("[exec-size-test] parent execve\n");
    char *child_argv[] = {"exec-size-test", "--child", 0};
    execve("/bin/exec-size-test", child_argv, environ);
    printf("[exec-size-test] execve fail\n");
    return 1;
}
