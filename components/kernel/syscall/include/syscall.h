/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_SYSCALL_H
#define OA_SYSCALL_H

typedef long (*oa_syscall_fn)(long a0, long a1, long a2, long a3, long a4, long a5);

int syscall_init(void);
int syscall_register(unsigned int nr, oa_syscall_fn fn);
long syscall_dispatch(unsigned int nr, long a0, long a1, long a2, long a3, long a4, long a5);
void syscall_set_switch_frame(void *frame);
void *syscall_take_switch_frame(void);

#endif
