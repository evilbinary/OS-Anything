/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Co-operative user-space threads for the microkernel libuser IPC backend.
 * One kernel task owns a small pool of coroutines; switching saves the
 * AArch64 callee-saved state on the outgoing stack and restores the next
 * thread's TPIDR_EL0 (TLS) before resuming it.
 */

#ifndef OA_UTHREAD_H
#define OA_UTHREAD_H

int oa_uthread_gettid(void);
long oa_uthread_clone(int flags, void (*entry)(void *), void *arg,
                      void *stack_top, unsigned long tls);
long oa_uthread_futex_wait(void *uaddr, unsigned int value);
long oa_uthread_futex_wait_timeout(void *uaddr, unsigned int value,
                                   unsigned long timeout_ms);
long oa_uthread_futex_wake(void *uaddr, int count);
long oa_uthread_set_tls(unsigned long tls);
unsigned long oa_uthread_get_tls(void);
void oa_uthread_reset(void);
int oa_uthread_is_worker(void);
void oa_uthread_exit(void) __attribute__((noreturn));
long oa_uthread_sleep_ms(unsigned long ms);

#endif
