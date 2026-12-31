/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 */

#ifndef OA_SIGNAL_MT_H
#define OA_SIGNAL_MT_H

typedef int signal_mt_pid_t;
typedef int signal_mt_tid_t;

#define OA_SIGNAL_MT_NSIG 64

#define OA_SIGNAL_MT_OK 0
#define OA_SIGNAL_MT_EINVAL (-22)
#define OA_SIGNAL_MT_ENOMEM (-12)
#define OA_SIGNAL_MT_EAGAIN (-11)
#define OA_SIGNAL_MT_ESRCH (-3)

int signal_mt_init(void);

int signal_mt_process_create(signal_mt_pid_t pid);
int signal_mt_process_fork(signal_mt_pid_t parent_pid,
                           signal_mt_pid_t child_pid);
int signal_mt_process_remove(signal_mt_pid_t pid);
int signal_mt_process_clear(signal_mt_pid_t pid);
int signal_mt_process_send(signal_mt_pid_t pid, int sig, int sender);
int signal_mt_process_send_info(signal_mt_pid_t pid, int sig, int sender,
                                int code, long long value);
int signal_mt_process_send_sigqueue(signal_mt_pid_t pid, int sig, int sender,
                                    long long value);
int signal_mt_process_take(signal_mt_pid_t pid, unsigned long mask, int *sig,
                           int *sender);
int signal_mt_process_take_info(signal_mt_pid_t pid, unsigned long mask,
                                int *sig, int *sender, int *code,
                                long long *value);
int signal_mt_process_set_blocked(signal_mt_pid_t pid, unsigned long mask);
int signal_mt_process_is_blocked(signal_mt_pid_t pid, int sig);
int signal_mt_process_deliverable(signal_mt_pid_t pid, int sig);

int signal_mt_thread_set_blocked(signal_mt_tid_t tid, unsigned long mask);
int signal_mt_thread_is_blocked(signal_mt_tid_t tid, int sig);
int signal_mt_thread_send(signal_mt_tid_t tid, int sig, int sender);
int signal_mt_thread_send_info(signal_mt_tid_t tid, int sig, int sender,
                               int code, long long value);
int signal_mt_thread_take(signal_mt_tid_t tid, int *sig, int *sender);
int signal_mt_thread_take_mask(signal_mt_tid_t tid, unsigned long mask,
                               int *sig, int *sender);
int signal_mt_thread_take_info(signal_mt_tid_t tid, int *sig, int *sender,
                               int *code, long long *value);
int signal_mt_thread_take_info_mask(signal_mt_tid_t tid, unsigned long mask,
                                    int *sig, int *sender, int *code,
                                    long long *value);
int signal_mt_thread_clear(signal_mt_tid_t tid);
int signal_mt_thread_copy(signal_mt_tid_t from_tid, signal_mt_tid_t to_tid);
int signal_mt_thread_deliverable(signal_mt_tid_t tid);

#endif
