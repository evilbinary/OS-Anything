/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_POSIX_H
#define OA_POSIX_H

int posix_init(void);
void posix_process_cleanup(int pid);
void posix_deliver_signal(unsigned long *frame);

#endif
