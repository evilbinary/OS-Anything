/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * libuser syscall backend: implements oa_* directly with SVC.
 */

#include "libuser.h"
#include "libuser_fd.h"

#ifndef OA_SYSCALL_BACKEND_EXTERNAL
long oa_syscall(long nr, long arg) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = arg;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    long rc = x0;
    (void)oa_sig_remote_check();
    return rc;
}

long oa_syscall3(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    long rc = x0;
    (void)oa_sig_remote_check();
    return rc;
}

long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    register long x4 asm("x4") = a3;
    register long x5 asm("x5") = a4;
    register long x6 asm("x6") = a5;
    asm volatile("svc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x6)
                 : "memory");
    long rc = x0;
    (void)oa_sig_remote_check();
    return rc;
}

long oa_current_tid(void) {
    register long x0 asm("x0") = OA_SYS_GETTID;
    register long x1 asm("x1") = 0;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}

long oa_yield(void) {
    return oa_syscall3(OA_SYS_YIELD, 0, 0, 0);
}

static long oa_syscall3_raw(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
#endif

/* Prefer kernel pipes when the kernel provides SYS_PIPE (cross-process
 * shell redirection); monolithic kernels without SYS_PIPE return -ENOSYS
 * and src/pipe.c falls back to in-process virtual pipes. */
long oa_syscall_pipe(int fds[2]) {
    if (!fds) {
        return -22;
    }
    long rc = oa_syscall(OA_SYS_PIPE, (long)fds);
    if (rc == 0) {
        oa_fd_bind_native(fds[0]);
        oa_fd_bind_native(fds[1]);
    }
    return rc;
}


static long backend_open(const char *path, int flags, int mode) {
    long rc = oa_syscall3(OA_SYS_OPEN, (long)path, flags, mode);
    if (rc >= 0) {
        oa_fd_bind_native((int)rc);
    }
    return rc;
}

static long backend_close(oa_fd_t *f) {
    return oa_syscall(OA_SYS_CLOSE, f->fd);
}

static long backend_lseek(oa_fd_t *f, long offset, int whence) {
    return oa_syscall3(OA_SYS_LSEEK, f->fd, offset, whence);
}

long oa_stat(const char *path, oa_stat_t *st) {
    return oa_syscall3(OA_SYS_STAT, (long)path, (long)st, 0);
}

long oa_mkdir(const char *path) {
    return oa_syscall(OA_SYS_MKDIR, (long)path);
}

long oa_unlink(const char *path) {
    return oa_syscall(OA_SYS_UNLINK, (long)path);
}

long oa_rmdir(const char *path) {
    return oa_syscall(OA_SYS_RMDIR, (long)path);
}

long oa_getdents(int fd, oa_dirent_t *out) {
    long n = oa_syscall3(OA_SYS_GETDENTS, fd, (long)out,
                         (long)sizeof(*out));
    return n > 0 ? 1 : n;
}

long oa_chdir(const char *path) {
    return oa_syscall(OA_SYS_CHDIR, (long)path);
}

long oa_getcwd(char *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_GETCWD, (long)buf, (long)len, 0);
}

static long backend_write(oa_fd_t *f, const void *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_WRITE, f->fd, (long)buf, (long)len);
}

static long backend_read(oa_fd_t *f, void *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_READ, f->fd, (long)buf, (long)len);
}

long oa_fork(void) {
    int sig_parent = oa_sig_fork_prepare();
    oa_virtual_fds_fork();
    long rc = oa_syscall(OA_SYS_FORK, 0);
    if (rc < 0) {
        oa_virtual_fds_fork_abort();
    } else if (rc == 0) {
        oa_sig_fork_child(sig_parent);
        oa_virtual_fds_fork_child_post();
    }
    return rc;
}

long oa_execve(const char *path, char *const argv[], char *const envp[]) {
    return oa_syscall3(OA_SYS_EXECVE, (long)path, (long)argv, (long)envp);
}

long oa_mmap(unsigned long len) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, 0, 0, -1, 0);
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, prot, 0, fd, (long)off);
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, prot, OA_MAP_SHARED,
                       fd, (long)off);
}

long oa_mmap_native(void *addr, unsigned long len, int prot, int flags,
                    int fd, long long off) {
    return oa_syscall6(OA_SYS_MMAP, (long)addr, (long)len, prot, flags,
                       fd, (long)off);
}

long oa_setpgid(long pid, long pgid) {
    return oa_syscall3(OA_SYS_SETPGID, pid, pgid, 0);
}

long oa_getpgid(long pid) {
    return oa_syscall(OA_SYS_GETPGID, pid);
}

long oa_setsid(void) {
    return oa_syscall(OA_SYS_SETSID, 0);
}

long oa_getsid(long pid) {
    return oa_syscall(OA_SYS_GETSID, pid);
}

long long oa_clock_offset_get(void) {
    return (long long)oa_syscall(OA_SYS_CLOCK_OFFSET, 0);
}

void oa_clock_offset_add(long long delta) {
    (void)oa_syscall(OA_SYS_CLOCK_ADJUST, (long)delta);
}

long oa_munmap(void *addr, unsigned long len) {
    return oa_syscall3(OA_SYS_MUNMAP, (long)addr, (long)len, 0);
}

long oa_kill_remote(long pid, long sig) {
    return oa_syscall3(OA_SYS_KILL, pid, sig, 0);
}

void oa_sig_mask_sync(unsigned long mask) {
    (void)oa_syscall(OA_SYS_SIGMASK, (long)mask);
}

long oa_exec_restore_pending(void) {
    return oa_syscall(OA_SYS_EXEC_TAKE, 0);
}

unsigned long oa_exec_fd_cursor(int fd) {
    (void)fd;
    return 0;
}

void oa_exec_fd_restore(int fd, const char *path, unsigned long cursor) {
    (void)path;
    (void)cursor;
    if (fd >= 0) {
        oa_fd_bind_native(fd);
    }
}

long oa_sig_remote_take(unsigned long mask, int *sender) {
    long packed = oa_syscall3_raw(OA_SYS_SIGNAL_TAKE, (long)mask, 0, 0);
    if (packed <= 0) {
        return 0;
    }
    int sig = (int)((unsigned long)packed & 0xffUL);
    if (sig <= 0) {
        return 0;
    }
    if (sender) {
        *sender = (int)((unsigned long)packed >> 8);
    }
    return sig;
}

long oa_sig_remote_take_info(unsigned long mask, oa_siginfo_t *info) {
    if (!info) {
        return -14;
    }
    return oa_syscall3_raw(OA_SYS_SIGNAL_TAKE_INFO, (long)mask, (long)info, 0);
}

long oa_sigqueue(long pid, long sig, long value) {
    return oa_syscall3(OA_SYS_SIGQUEUE, pid, sig, value);
}

long oa_set_euid_sync(long uid) {
    return oa_syscall(OA_SYS_SET_EUID, uid);
}

long oa_set_sched_priority(long target, long priority) {
    return oa_syscall3(OA_SYS_SET_PRIORITY, target, priority, 0);
}

void oa_nocldwait_sync(int on) {
    (void)oa_syscall(OA_SYS_SET_NOCLDWAIT, on ? 1 : 0);
}

static long backend_dup(oa_fd_t *f, int newfd) {
    long rc = newfd < 0
                  ? oa_syscall(OA_SYS_DUP, f->fd)
                  : oa_syscall3(OA_SYS_DUP2, f->fd, newfd, 0);
    if (rc >= 0) {
        oa_fd_bind_native((int)rc);
    }
    return rc;
}

long oa_wait_nohang(long pid) {
    return oa_syscall(OA_SYS_WAIT_NOHANG, pid);
}

long oa_wait_raw(long pid, int *raw, int nohang) {
    return oa_syscall3(OA_SYS_WAIT_PID, pid, (long)raw, nohang);
}


long oa_mprotect(void *addr, unsigned long len, int prot) {
    return oa_syscall3(OA_SYS_MPROTECT, (long)addr, (long)len, prot);
}

long oa_msync(void *addr, unsigned long len) {
    return oa_syscall3(OA_SYS_MSYNC, (long)addr, (long)len, 0);
}

static long backend_fstat(oa_fd_t *f, oa_stat_t *st) {
    return oa_syscall3(OA_SYS_FSTAT, f->fd, (long)st, 0);
}

static long backend_fsync(oa_fd_t *f) {
    return oa_syscall(OA_SYS_FSYNC, f->fd);
}

long oa_ftruncate(int fd, unsigned long len) {
    return oa_syscall3(OA_SYS_FTRUNCATE, fd, (long)len, 0);
}

long oa_rename(const char *oldpath, const char *newpath) {
    return oa_syscall3(OA_SYS_RENAME, (long)oldpath, (long)newpath, 0);
}

long oa_symlink(const char *target, const char *linkpath) {
    return oa_syscall3(OA_SYS_SYMLINK, (long)target, (long)linkpath, 0);
}

long oa_link(const char *oldpath, const char *newpath) {
    return oa_syscall3(OA_SYS_LINK, (long)oldpath, (long)newpath, 0);
}

long oa_readlink(const char *path, char *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_READLINK, (long)path, (long)buf, (long)len);
}

long oa_lstat(const char *path, oa_stat_t *st) {
    return oa_syscall3(OA_SYS_LSTAT, (long)path, (long)st, 0);
}

long oa_chmod(const char *path, unsigned int mode) {
    return oa_syscall3(OA_SYS_CHMOD, (long)path, (long)mode, 0);
}

long oa_fchmod(int fd, unsigned int mode) {
    return oa_syscall3(OA_SYS_FCHMOD, fd, (long)mode, 0);
}

long oa_chown(const char *path, int uid, int gid) {
    return oa_syscall3(OA_SYS_CHOWN, (long)path, (long)uid, (long)gid);
}

long oa_lchown(const char *path, int uid, int gid) {
    return oa_syscall3(OA_SYS_LCHOWN, (long)path, (long)uid, (long)gid);
}

long oa_fchown(int fd, int uid, int gid) {
    return oa_syscall3(OA_SYS_FCHOWN, fd, (long)uid, (long)gid);
}

long oa_getpid(void) {
    return oa_syscall(OA_SYS_GETPID, 0);
}

long oa_getppid(void) {
    return oa_syscall(OA_SYS_GETPPID, 0);
}

/* The baremetal/monolithic syscall table is single-user until a process uid
 * ABI is added there; keep the explicit single-user semantics. */
long oa_getuid(void) {
    return 0;
}

long oa_geteuid(void) {
    return 0;
}

long oa_setuid(long uid) {
    return uid == 0 ? 0 : -1;
}

long oa_getgid(void) {
    return 0;
}

long oa_getegid(void) {
    return 0;
}

long oa_gettid(void) {
    return oa_syscall(OA_SYS_GETTID, 0);
}

long oa_exit(int code) {
    return oa_syscall(OA_SYS_EXIT, code);
}

long oa_exit_group(int code) {
    return oa_syscall(OA_SYS_EXIT_GROUP, code);
}

long oa_set_tls(unsigned long tls) {
    return oa_syscall(OA_SYS_SET_TLS, (long)tls);
}

unsigned long oa_get_tls(void) {
    return (unsigned long)oa_syscall(OA_SYS_GET_TLS, 0);
}

long oa_clone(int flags, void (*entry)(void *), void *arg,
              void *stack_top, unsigned long tls) {
    return oa_syscall6(OA_SYS_CLONE, flags, (long)entry, (long)arg,
                       (long)stack_top, (long)tls, 0);
}

long oa_clone_tid(int flags, void (*entry)(void *), void *arg,
                  void *stack_top, unsigned long tls, int *ptid) {
    return oa_syscall6(OA_SYS_CLONE, flags, (long)entry, (long)arg,
                       (long)stack_top, (long)tls, (long)ptid);
}

long oa_thread_interrupt(long tid) {
    return oa_syscall(OA_SYS_THREAD_INTERRUPT, tid);
}

long oa_tkill(long tid, long sig) {
    return oa_syscall3(OA_SYS_TKILL, tid, sig, 0);
}

void oa_sig_register_trampoline(unsigned long addr) {
    (void)oa_syscall(OA_SYS_SIG_TRAMPOLINE, (long)addr);
}

long oa_futex_wait(void *uaddr, unsigned int value, int priv) {
    return oa_syscall6(OA_SYS_FUTEX,
                       OA_FUTEX_WAIT | (priv ? OA_FUTEX_PRIVATE : 0),
                       (long)uaddr, (long)value, 0, 0, 0);
}

long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms, int priv) {
    return oa_syscall6(OA_SYS_FUTEX,
                       OA_FUTEX_WAIT_TIMEOUT | (priv ? OA_FUTEX_PRIVATE : 0),
                       (long)uaddr, (long)value, (long)timeout_ms, 0, 0);
}

long oa_futex_wake(void *uaddr, int count, int priv) {
    return oa_syscall6(OA_SYS_FUTEX,
                       OA_FUTEX_WAKE | (priv ? OA_FUTEX_PRIVATE : 0),
                       (long)uaddr, (long)count, 0, 0, 0);
}

long oa_brk(unsigned long addr) {
    return oa_syscall(OA_SYS_BRK, (long)addr);
}

long oa_sleep_ms(unsigned long ms) {
    if (ms == 0) {
        return 0;
    }
    static int sleep_word;
    unsigned long long remaining = (unsigned long long)ms;
    for (;;) {
        unsigned long seq = oa_sig_interrupt_count();
        long long before = oa_clock_ms();
        unsigned long wait = remaining > 0x7fffffffULL
                                 ? 0x7fffffffUL
                                 : (unsigned long)remaining;
        long rc = oa_futex_wait_timeout(&sleep_word, 0, wait, 1);
        if (rc == OA_FUTEX_CANCELED) {
            return -4;
        }
        int delivered = oa_sig_remote_check();
        if (rc == -4 && delivered == 0) {
            rc = 0;
        }
        if (oa_sig_interrupt_count() != seq || rc == -4) {
            return -4;
        }
        if (rc < 0 && rc != -11 && rc != -95 && rc != -38) {
            return rc;
        }
        long long now = oa_clock_ms();
        long long elapsed =
            (before >= 0 && now >= before) ? now - before : 1;
        if (elapsed <= 0) {
            elapsed = 1;
        }
        if ((unsigned long long)elapsed >= remaining) {
            return 0;
        }
        remaining -= (unsigned long long)elapsed;
    }
}

long oa_clock_ms(void) {
    long ticks = oa_syscall(OA_SYS_TICKS, 0);
    if (ticks < 0) {
        return ticks;
    }
    /* kernel-pro timer runs at 100 Hz (10 ms per tick). */
    return ticks * 10L;
}

long oa_getcpu(void) {
    return oa_syscall(OA_SYS_GETCPU, 0);
}

long oa_setaffinity(int pid, int cpu) {
    return oa_syscall3(OA_SYS_SETAFFINITY, pid, cpu, 0);
}

long oa_ps(char *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_PS, (long)buf, (long)len, 0);
}

long oa_poweroff(void) {
    return oa_syscall(OA_SYS_POWEROFF, 0);
}

extern void oa_backend_console_wait(void) __attribute__((weak));

long oa_read_line(char *buf, int max) {
    int len = 0;
    static int swallow_lf = 0;
    for (;;) {
        char c = 0;
        long n = oa_syscall3(OA_SYS_READ, 0, (long)&c, 1);
        if (n <= 0) {
            if (len == 0 && oa_backend_console_wait) {
                oa_backend_console_wait();
            }
            continue;
        }
        if (c == '\n' && swallow_lf) {
            swallow_lf = 0;
            continue;
        }
        swallow_lf = 0;
        if (c == '\r') {
            swallow_lf = 1;
        }
        if (c == '\r' || c == '\n') {
            oa_write(1, "\n", 1);
            buf[len] = 0;
            return len;
        }
        if (c == 8 || c == 127) {
            if (len > 0) {
                len--;
                oa_write(1, "\b \b", 3);
            }
            continue;
        }
        if (len < max - 1) {
            buf[len++] = c;
            oa_write(1, &c, 1);
        }
    }
}

const oa_fd_ops_t oa_backend_fd_ops = {
    .open = backend_open,
    .read = backend_read,
    .write = backend_write,
    .close = backend_close,
    .lseek = backend_lseek,
    .fstat = backend_fstat,
    .poll = 0,
    .fsync = backend_fsync,
    .dup = backend_dup,
    .set_nonblock = 0,
};
