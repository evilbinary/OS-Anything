/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "syscall.h"

#define OA_SYSCALL_MAX 128

static oa_syscall_fn g_table[OA_SYSCALL_MAX];
static void *g_switch_frame;

int syscall_init(void) {
    for (int i = 0; i < OA_SYSCALL_MAX; i++) {
        g_table[i] = 0;
    }
    g_switch_frame = 0;
    return 0;
}

int syscall_register(unsigned int nr, oa_syscall_fn fn) {
    if (nr >= OA_SYSCALL_MAX || !fn) {
        return -22;
    }
    g_table[nr] = fn;
    return 0;
}

long syscall_dispatch(unsigned int nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    if (nr < OA_SYSCALL_MAX && g_table[nr]) {
        return g_table[nr](a0, a1, a2, a3, a4, a5);
    }
    return -38;
}

void syscall_set_switch_frame(void *frame) {
    g_switch_frame = frame;
}

void *syscall_take_switch_frame(void) {
    void *frame = g_switch_frame;
    g_switch_frame = 0;
    return frame;
}
