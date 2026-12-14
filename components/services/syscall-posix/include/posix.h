/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_POSIX_H
#define OA_POSIX_H

#include "aspace.h"

int posix_init(void);
void posix_process_cleanup(int pid);
void posix_deliver_signal(unsigned long *frame);
void posix_set_idle_space(oa_aspace_t space);
int posix_pick_next(int current);
int posix_take_exec_pending(void);
void posix_idle_release(oa_aspace_t old_space) __attribute__((noreturn));

#endif
