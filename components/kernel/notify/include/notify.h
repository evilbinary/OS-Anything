/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Asynchronous notification objects and wait queues.
 */

#ifndef OA_NOTIFY_H
#define OA_NOTIFY_H

#define OA_NOTIFY_RIGHT_SIGNAL (1U << 0)
#define OA_NOTIFY_RIGHT_WAIT (1U << 1)
#define OA_NOTIFY_RIGHTS (OA_NOTIFY_RIGHT_SIGNAL | OA_NOTIFY_RIGHT_WAIT)

#define OA_NOTIFY_SIGNAL_WAKE_ALL 0
#define OA_NOTIFY_SIGNAL_WAKE_ONE 1

void notify_init(void);
void notify_set_wake_hook(void (*fn)(int pid));

int notify_create(int pid, unsigned int rights);
int notify_grant(int pid, int target, long id, unsigned int rights);
int notify_signal(int pid, long id, unsigned long bits);
int notify_signal_mode(int pid, long id, unsigned long bits, unsigned int mode);
long notify_wait_try(int pid, long id, unsigned long mask);
int notify_wait_register(int pid, long id, unsigned long mask);
int notify_revoke(int pid, long id);
int notify_destroy(int pid, long id);
void notify_release(int pid);

#endif
