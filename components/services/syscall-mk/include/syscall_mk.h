/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#ifndef OA_SYSCALL_MK_H
#define OA_SYSCALL_MK_H

int mk_syscall_init(int console_pid, int clock_pid);
void mk_syscall_set_service(int service_pid);
void mk_syscall_set_irq(unsigned int role, unsigned int irq);
void *mk_exit_current(int code);

#endif
