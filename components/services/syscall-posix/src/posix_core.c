/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * POSIX syscall aggregator.  The posix-* feature components own the
 * implementations and expose posix.<category>.v1 interfaces; this file is
 * the only place that assigns syscall numbers and registers handlers.
 */

#include "posix.h"
#include "syscall.h"
#include "posix_core.h"
#include "posix_fs.h"
#include "posix_pipe.h"
#include "posix_mmap.h"
#include "posix_signal.h"
#include "posix_proc.h"
#include "posix_net.h"

#define SYS_WRITE 1
#define SYS_PID 2
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_CLOSE 5
#define SYS_TICKS 6
#define SYS_WAIT 7
#define SYS_LSEEK 8
#define SYS_MMAP 9
#define SYS_UNLINK 10
#define SYS_MKDIR 11
#define SYS_STAT 12
#define SYS_GETDENTS 13
#define SYS_RMDIR 14
#define SYS_CHDIR 15
#define SYS_GETCWD 16
#define SYS_GETPID 39
#define SYS_SPAWN 40
#define SYS_EXECVE 41
#define SYS_PIPE 42
#define SYS_FORK 43
#define SYS_MUNMAP 44
#define SYS_KILL 45
#define SYS_DUP 46
#define SYS_DUP2 47
#define SYS_WAIT_NOHANG 48
#define SYS_SIGACTION 49
#define SYS_SIGRETURN 50
#define SYS_SIGPROCMASK 51
#define SYS_MPROTECT 52
#define SYS_MSYNC 53
#define SYS_FSTAT 54
#define SYS_POWEROFF 55
#define SYS_PS 56
#define SYS_GETCPU 57
#define SYS_SETAFFINITY 58
#define SYS_EXIT 60
#define SYS_NET_OPEN 84
#define SYS_NET_CLOSE 85
#define SYS_NET_MAC 86
#define SYS_NET_LINK 87
#define SYS_NET_INFO 88
#define SYS_NET_READ 89
#define SYS_NET_WRITE 90
#define SYS_NET_STATS 91
#define SYS_SIGNAL_TAKE 82

long posix_open(long path, long flags, long a2, long a3, long a4, long a5) {
    return posix_fs_open(path, flags, a2, a3, a4, a5);
}

long posix_read(long fd, long buf, long len, long a3, long a4, long a5) {
    return posix_fs_read(fd, buf, len, a3, a4, a5);
}

long posix_write(long fd, long buf, long len, long a3, long a4, long a5) {
    return posix_fs_write(fd, buf, len, a3, a4, a5);
}

long posix_close(long fd, long a1, long a2, long a3, long a4, long a5) {
    return posix_fs_close(fd, a1, a2, a3, a4, a5);
}

long posix_dup(long oldfd, long a1, long a2, long a3, long a4, long a5) {
    return posix_fs_dup(oldfd, a1, a2, a3, a4, a5);
}

long posix_dup2(long oldfd, long newfd, long a2, long a3, long a4, long a5) {
    return posix_fs_dup2(oldfd, newfd, a2, a3, a4, a5);
}

long posix_lseek(long fd, long offset, long whence, long a3, long a4,
                 long a5) {
    return posix_fs_lseek(fd, offset, whence, a3, a4, a5);
}

long posix_unlink(long path, long a1, long a2, long a3, long a4, long a5) {
    return posix_fs_unlink(path, a1, a2, a3, a4, a5);
}

long posix_mkdir(long path, long mode, long a2, long a3, long a4, long a5) {
    return posix_fs_mkdir(path, mode, a2, a3, a4, a5);
}

long posix_stat(long path, long out, long a2, long a3, long a4, long a5) {
    return posix_fs_stat(path, out, a2, a3, a4, a5);
}

long posix_getdents(long fd, long buf, long len, long a3, long a4, long a5) {
    return posix_fs_getdents(fd, buf, len, a3, a4, a5);
}

long posix_rmdir(long path, long a1, long a2, long a3, long a4, long a5) {
    return posix_fs_rmdir(path, a1, a2, a3, a4, a5);
}

long posix_chdir(long path, long a1, long a2, long a3, long a4, long a5) {
    return posix_fs_chdir(path, a1, a2, a3, a4, a5);
}

long posix_getcwd(long buf, long len, long a2, long a3, long a4, long a5) {
    return posix_fs_getcwd(buf, len, a2, a3, a4, a5);
}

long posix_fork(long a0, long a1, long a2, long a3, long a4, long a5) {
    return posix_proc_fork(a0, a1, a2, a3, a4, a5);
}

long posix_exit(long status, long a1, long a2, long a3, long a4, long a5) {
    return posix_proc_exit(status, a1, a2, a3, a4, a5);
}

long posix_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    return posix_proc_getpid(a0, a1, a2, a3, a4, a5);
}

long posix_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    return posix_proc_getcpu(a0, a1, a2, a3, a4, a5);
}

long posix_setaffinity(long pid, long cpu, long a2, long a3, long a4,
                       long a5) {
    return posix_proc_setaffinity(pid, cpu, a2, a3, a4, a5);
}

long posix_wait(long pid, long a1, long a2, long a3, long a4, long a5) {
    return posix_proc_wait(pid, a1, a2, a3, a4, a5);
}

long posix_wait_nohang(long pid, long a1, long a2, long a3, long a4,
                       long a5) {
    return posix_proc_wait_nohang(pid, a1, a2, a3, a4, a5);
}

long posix_kill(long pid, long sig, long a2, long a3, long a4, long a5) {
    return posix_signal_kill(pid, sig, a2, a3, a4, a5);
}

long posix_signal_take_syscall(long mask, long a1, long a2, long a3,
                               long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return posix_signal_take((unsigned long)mask);
}

long posix_sigaction(long sig, long handler, long a2, long a3, long a4,
                     long a5) {
    return posix_signal_sigaction(sig, handler, a2, a3, a4, a5);
}

long posix_sigreturn(long a0, long a1, long a2, long a3, long a4, long a5) {
    return posix_signal_sigreturn(a0, a1, a2, a3, a4, a5);
}

long posix_sigprocmask(long how, long mask, long a2, long a3, long a4,
                       long a5) {
    return posix_signal_sigprocmask(how, mask, a2, a3, a4, a5);
}

long posix_spawn(long path, long argv, long envp, long stdin_fd,
                 long stdout_fd, long stderr_fd) {
    return posix_proc_spawn(path, argv, envp, stdin_fd, stdout_fd, stderr_fd);
}

long posix_execve(long path, long argv, long envp, long a3, long a4,
                  long a5) {
    return posix_proc_execve(path, argv, envp, a3, a4, a5);
}

long posix_pipe(long fds_ptr, long a1, long a2, long a3, long a4, long a5) {
    return posix_pipe_create(fds_ptr, a1, a2, a3, a4, a5);
}

long posix_mmap(long addr, long len, long prot, long flags, long fd,
                long off) {
    return posix_mmap_map(addr, len, prot, flags, fd, off);
}

long posix_munmap(long addr, long len, long a2, long a3, long a4, long a5) {
    return posix_mmap_munmap(addr, len, a2, a3, a4, a5);
}

long posix_mprotect(long addr, long len, long prot, long a3, long a4,
                    long a5) {
    return posix_mmap_mprotect(addr, len, prot, a3, a4, a5);
}

long posix_msync(long addr, long len, long a2, long a3, long a4, long a5) {
    return posix_mmap_msync(addr, len, a2, a3, a4, a5);
}

long posix_fstat(long fd, long buf, long a2, long a3, long a4, long a5) {
    return posix_fs_fstat(fd, buf, a2, a3, a4, a5);
}

static long posix_pid(long ptr, long a1, long a2, long a3, long a4,
                      long a5) {
    return posix_proc_pid(ptr, a1, a2, a3, a4, a5);
}

static long posix_ticks(long a0, long a1, long a2, long a3, long a4,
                        long a5) {
    return posix_proc_ticks(a0, a1, a2, a3, a4, a5);
}

static long posix_ps(long buf, long len, long a2, long a3, long a4,
                     long a5) {
    return posix_proc_ps(buf, len, a2, a3, a4, a5);
}

static long posix_poweroff(long a0, long a1, long a2, long a3, long a4,
                           long a5) {
    return posix_proc_poweroff(a0, a1, a2, a3, a4, a5);
}

static void cleanup_modules(int pid) {
    posix_pipe_cleanup(pid);
    posix_fs_cleanup(pid);
    posix_mmap_cleanup(pid);
    posix_signal_cleanup(pid);
}

void posix_process_cleanup(int pid) {
    cleanup_modules(pid);
}

void posix_deliver_signal(unsigned long *frame) {
    posix_signal_deliver(frame);
}

void posix_set_idle_space(oa_aspace_t space) {
    posix_core_set_idle_space(space);
}

int posix_take_exec_pending(void) {
    return posix_proc_take_exec_pending();
}

int posix_pick_next(int current) {
    return posix_core_pick_next(current);
}

void posix_idle_release(oa_aspace_t old_space) {
    posix_core_idle_release(old_space);
}

int posix_init(void) {
    posix_core_init();
    posix_fs_init();
    posix_pipe_init();
    posix_mmap_init();
    posix_signal_init();
    posix_proc_init();
    posix_core_set_cleanup_hook(cleanup_modules);

    syscall_register(SYS_PID, posix_pid);
    syscall_register(SYS_TICKS, posix_ticks);
    syscall_register(SYS_POWEROFF, posix_poweroff);
    syscall_register(SYS_PS, posix_ps);
    syscall_register(SYS_WRITE, posix_write);
    syscall_register(SYS_OPEN, posix_open);
    syscall_register(SYS_READ, posix_read);
    syscall_register(SYS_CLOSE, posix_close);
    syscall_register(SYS_LSEEK, posix_lseek);
    syscall_register(SYS_UNLINK, posix_unlink);
    syscall_register(SYS_MKDIR, posix_mkdir);
    syscall_register(SYS_STAT, posix_stat);
    syscall_register(SYS_GETDENTS, posix_getdents);
    syscall_register(SYS_RMDIR, posix_rmdir);
    syscall_register(SYS_CHDIR, posix_chdir);
    syscall_register(SYS_GETCWD, posix_getcwd);
    syscall_register(SYS_WAIT, posix_wait);
    syscall_register(SYS_MMAP, posix_mmap);
    syscall_register(SYS_GETPID, posix_getpid);
    syscall_register(SYS_SPAWN, posix_spawn);
    syscall_register(SYS_EXECVE, posix_execve);
    syscall_register(SYS_PIPE, posix_pipe);
    syscall_register(SYS_FORK, posix_fork);
    syscall_register(SYS_MUNMAP, posix_munmap);
    syscall_register(SYS_KILL, posix_kill);
    syscall_register(SYS_DUP, posix_dup);
    syscall_register(SYS_DUP2, posix_dup2);
    syscall_register(SYS_WAIT_NOHANG, posix_wait_nohang);
    syscall_register(SYS_SIGACTION, posix_sigaction);
    syscall_register(SYS_SIGRETURN, posix_sigreturn);
    syscall_register(SYS_SIGPROCMASK, posix_sigprocmask);
    syscall_register(SYS_MPROTECT, posix_mprotect);
    syscall_register(SYS_MSYNC, posix_msync);
    syscall_register(SYS_FSTAT, posix_fstat);
    syscall_register(SYS_GETCPU, posix_getcpu);
    syscall_register(SYS_SETAFFINITY, posix_setaffinity);
    syscall_register(SYS_EXIT, posix_exit);
    syscall_register(SYS_NET_OPEN, posix_net_open);
    syscall_register(SYS_NET_CLOSE, posix_net_close);
    syscall_register(SYS_NET_MAC, posix_net_mac);
    syscall_register(SYS_NET_LINK, posix_net_link);
    syscall_register(SYS_NET_INFO, posix_net_info);
    syscall_register(SYS_NET_READ, posix_net_read);
    syscall_register(SYS_NET_WRITE, posix_net_write);
    syscall_register(SYS_NET_STATS, posix_net_stats);
    syscall_register(SYS_SIGNAL_TAKE, posix_signal_take_syscall);
    return 0;
}
