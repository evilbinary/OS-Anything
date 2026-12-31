/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic core syscall interface (mono.syscall.v1).
 */

#ifndef OA_MONO_SYSCALL_H
#define OA_MONO_SYSCALL_H

typedef long (*mono_syscall_fn)(long, long, long, long, long, long);

#define OA_MONO_SYSCALL_MAX 128

/* Compatible with existing libuser/syscall-posix numbers. */
#define OA_MONO_SYS_WRITE 1
#define OA_MONO_SYS_OPEN 3
#define OA_MONO_SYS_READ 4
#define OA_MONO_SYS_CLOSE 5
#define OA_MONO_SYS_LSEEK 8
#define OA_MONO_SYS_MMAP 9
#define OA_MONO_SYS_UNLINK 10
#define OA_MONO_SYS_MKDIR 11
#define OA_MONO_SYS_STAT 12
#define OA_MONO_SYS_GETDENTS 13
#define OA_MONO_SYS_RMDIR 14
#define OA_MONO_SYS_CHDIR 15
#define OA_MONO_SYS_GETCWD 16
#define OA_MONO_SYS_TICKS 6
#define OA_MONO_SYS_GETPID 39
#define OA_MONO_SYS_EXECVE 41
#define OA_MONO_SYS_FORK 43
#define OA_MONO_SYS_MUNMAP 44
#define OA_MONO_SYS_DUP 46
#define OA_MONO_SYS_DUP2 47
#define OA_MONO_SYS_MPROTECT 52
#define OA_MONO_SYS_MSYNC 53
#define OA_MONO_SYS_FSTAT 54
#define OA_MONO_SYS_POWEROFF 55
#define OA_MONO_SYS_EXIT 60

/* Monolithic threading/TLS extension numbers. */
#define OA_MONO_SYS_GETTID 61
#define OA_MONO_SYS_EXIT_GROUP 62
#define OA_MONO_SYS_SET_TLS 63
#define OA_MONO_SYS_GET_TLS 64
#define OA_MONO_SYS_CLONE 65
#define OA_MONO_SYS_FUTEX 66
#define OA_MONO_SYS_BRK 67
#define OA_MONO_SYS_FTRUNCATE 68
#define OA_MONO_SYS_RENAME 69
#define OA_MONO_SYS_FORK 43
#define OA_MONO_SYS_KILL 45
#define OA_MONO_SYS_WAIT_PID 74
#define OA_MONO_SYS_SYMLINK 70
#define OA_MONO_SYS_LINK 71
#define OA_MONO_SYS_READLINK 72
#define OA_MONO_SYS_LSTAT 73
#define OA_MONO_SYS_CHMOD 75
#define OA_MONO_SYS_FCHMOD 76
#define OA_MONO_SYS_CHOWN 77
#define OA_MONO_SYS_LCHOWN 78
#define OA_MONO_SYS_FCHOWN 79
#define OA_MONO_SYS_GETPPID 80
#define OA_MONO_SYS_FSYNC 81
#define OA_MONO_SYS_SIGNAL_TAKE 82
#define OA_MONO_SYS_EXEC_TAKE 83
#define OA_MONO_SYS_CLOCK_OFFSET 92
#define OA_MONO_SYS_CLOCK_ADJUST 93
#define OA_MONO_SYS_SETPGID 94
#define OA_MONO_SYS_GETPGID 95
#define OA_MONO_SYS_SETSID 96
#define OA_MONO_SYS_GETSID 97
#define OA_MONO_SYS_SIGMASK 98
#define OA_MONO_SYS_TIMER_CREATE 99
#define OA_MONO_SYS_TIMER_SETTIME 100
#define OA_MONO_SYS_TIMER_GETTIME 101
#define OA_MONO_SYS_TIMER_GETOVERRUN 102
#define OA_MONO_SYS_TIMER_DELETE 103
#define OA_MONO_SYS_THREAD_INTERRUPT 104
#define OA_MONO_SYS_TKILL 105
#define OA_MONO_SYS_SIG_ASYNC_RETURN 106
#define OA_MONO_SYS_SIG_TRAMPOLINE 107
#define OA_MONO_SYS_SIGQUEUE 108
#define OA_MONO_SYS_SIGNAL_TAKE_INFO 109
#define OA_MONO_SYS_SET_EUID 110
#define OA_MONO_SYS_SET_PRIORITY 111
#define OA_MONO_SYS_SET_NOCLDWAIT 112
#define OA_MONO_SYS_YIELD 113

#define OA_MONO_FUTEX_WAIT 0
#define OA_MONO_FUTEX_WAKE 1
#define OA_MONO_FUTEX_WAIT_TIMEOUT 2
#define OA_MONO_FUTEX_PRIVATE 0x100

int mono_syscall_init(void);
int mono_syscall_register(unsigned int nr, mono_syscall_fn fn);
long mono_syscall_dispatch(unsigned int nr,
                           long a0, long a1, long a2,
                           long a3, long a4, long a5);
long mono_syscall_dispatch_frame(unsigned int nr,
                                 long a0, long a1, long a2,
                                 long a3, long a4, long a5,
                                 void *frame);
void *mono_syscall_current_frame(void);

#endif
