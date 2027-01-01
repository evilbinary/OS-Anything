/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_POSIX_PROC_H
#define OA_POSIX_PROC_H

int posix_proc_init(void);
int posix_proc_take_exec_pending(void);
long posix_proc_wait(long pid, long a1, long a2, long a3, long a4, long a5);
long posix_proc_wait_nohang(long pid, long a1, long a2, long a3, long a4,
                            long a5);
#if defined(__wasm__)
int posix_proc_park_current(void);
int posix_proc_resume_blocked(void);
#endif
long posix_proc_spawn(long path, long argv, long envp, long stdin_fd,
                      long stdout_fd, long stderr_fd);
long posix_proc_execve(long path, long argv, long envp, long a3, long a4,
                       long a5);
long posix_proc_fork(long a0, long a1, long a2, long a3, long a4, long a5);
long posix_proc_exit(long status, long a1, long a2, long a3, long a4,
                     long a5);
long posix_proc_getpid(long a0, long a1, long a2, long a3, long a4, long a5);
long posix_proc_getcpu(long a0, long a1, long a2, long a3, long a4, long a5);
long posix_proc_setaffinity(long pid, long cpu, long a2, long a3, long a4,
                            long a5);
long posix_proc_pid(long ptr, long a1, long a2, long a3, long a4, long a5);
long posix_proc_ticks(long a0, long a1, long a2, long a3, long a4, long a5);
long posix_proc_ps(long buf, long len, long a2, long a3, long a4, long a5);
long posix_proc_poweroff(long a0, long a1, long a2, long a3, long a4,
                         long a5);

#endif /* OA_POSIX_PROC_H */
