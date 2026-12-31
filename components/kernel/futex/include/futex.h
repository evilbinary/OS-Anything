/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Kernel futex wait queues (futex.v1).
 */

#ifndef OA_FUTEX_H
#define OA_FUTEX_H

#define OA_FUTEX_OK 0
#define OA_FUTEX_EAGAIN (-11)
#define OA_FUTEX_ENOMEM (-12)
#define OA_FUTEX_EINVAL (-22)

int futex_init(void);
int futex_wait(void *uaddr, unsigned int expected);
int futex_wait_priv(void *uaddr, unsigned int expected, int priv);
int futex_wait_until(void *uaddr, unsigned int expected,
                     unsigned long long deadline_ticks);
int futex_wait_until_priv(void *uaddr, unsigned int expected,
                          unsigned long long deadline_ticks, int priv);
int futex_wake(void *uaddr, int count);
int futex_wake_priv(void *uaddr, int count, int priv);
int futex_wake_expired(unsigned long long now_ticks);
int futex_remove_tid(int tid);
int futex_remove_pid(int pid);
int futex_interrupt_pid(int pid);
int futex_interrupt_tid(int tid);
int futex_cancel_tid(int tid);

#endif
