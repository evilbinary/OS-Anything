/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_POSIX_SIGNAL_H
#define OA_POSIX_SIGNAL_H

int posix_signal_init(void);
void posix_signal_cleanup(int pid);
void posix_signal_deliver(unsigned long *frame);
void posix_signal_reset_exec(int pid);
void posix_signal_fork(int parent, int child);
long posix_signal_sigaction(long sig, long handler, long a2, long a3,
                            long a4, long a5);
long posix_signal_sigreturn(long a0, long a1, long a2, long a3, long a4,
                            long a5);
long posix_signal_sigprocmask(long how, long mask, long a2, long a3,
                              long a4, long a5);
long posix_signal_kill(long pid, long sig, long a2, long a3, long a4,
                       long a5);
int posix_signal_send(int pid, int sig);
long posix_signal_take(unsigned long mask);

#endif /* OA_POSIX_SIGNAL_H */
