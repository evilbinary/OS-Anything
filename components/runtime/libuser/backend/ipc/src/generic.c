/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * libuser IPC backend: generic oa_* implemented on top of mk/fs.
 */

#include "libuser.h"
#include "mk.h"
#include "fs.h"

#define OA_IPC_EBADF (-9)
#define OA_IPC_ENOSYS (-95)

long oa_open(const char *path, int flags, int mode) {
    (void)mode;
    return fs_open(path, flags);
}

long oa_close(int fd) {
    return fs_close(fd);
}

long oa_lseek(int fd, long offset, int whence) {
    return fs_lseek(fd, offset, whence);
}

long oa_stat(const char *path, oa_stat_t *st) {
    fs_stat_t info;
    long rc = fs_stat(path, &info);
    if (rc >= 0 && st) {
        st->type = info.type;
        st->size = info.size;
    }
    return rc;
}

long oa_mkdir(const char *path) {
    return fs_mkdir(path);
}

long oa_unlink(const char *path) {
    return fs_unlink(path);
}

long oa_chdir(const char *path) {
    return fs_chdir(path);
}

long oa_getcwd(char *buf, unsigned long len) {
    return fs_getcwd(buf, len);
}

long oa_write(int fd, const void *buf, unsigned long len) {
    if (fd == 1 || fd == 2) {
        return mk_console_write_raw(buf, len);
    }
    if (fd >= FS_FD_FIRST) {
        return fs_write_raw(fd, buf, len);
    }
    return OA_IPC_EBADF;
}

long oa_read(int fd, void *buf, unsigned long len) {
    if (fd == 0) {
        /* console is line-oriented in the microkernel profile */
        return OA_IPC_ENOSYS;
    }
    if (fd >= FS_FD_FIRST) {
        return fs_read(fd, buf, len);
    }
    return OA_IPC_EBADF;
}

long oa_pipe(int fds[2]) {
    (void)fds;
    return OA_IPC_ENOSYS;
}

long oa_fork(void) {
    return OA_IPC_ENOSYS;
}

long oa_mmap(unsigned long len) {
    (void)len;
    return OA_IPC_ENOSYS;
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off,
                          int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_IPC_ENOSYS;
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off,
                            int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_IPC_ENOSYS;
}

long oa_munmap(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_IPC_ENOSYS;
}

long oa_kill(long pid, long sig) {
    (void)pid;
    (void)sig;
    return OA_IPC_ENOSYS;
}

long oa_dup(int fd) {
    (void)fd;
    return OA_IPC_ENOSYS;
}

long oa_dup2(int oldfd, int newfd) {
    (void)oldfd;
    (void)newfd;
    return OA_IPC_ENOSYS;
}

long oa_wait_nohang(long pid) {
    (void)pid;
    return OA_IPC_ENOSYS;
}

long oa_signal(int sig, oa_sighandler_t handler) {
    (void)sig;
    (void)handler;
    return OA_IPC_ENOSYS;
}

long oa_sigprocmask(int how, unsigned int mask) {
    (void)how;
    (void)mask;
    return OA_IPC_ENOSYS;
}

long oa_mprotect(void *addr, unsigned long len, int prot) {
    (void)addr;
    (void)len;
    (void)prot;
    return OA_IPC_ENOSYS;
}

long oa_msync(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_IPC_ENOSYS;
}

long oa_fstat(int fd, oa_stat_t *st) {
    (void)fd;
    (void)st;
    return OA_IPC_ENOSYS;
}

long oa_getpid(void) {
    return OA_IPC_ENOSYS;
}

long oa_gettid(void) {
    return OA_IPC_ENOSYS;
}

long oa_exit(int code) {
    (void)code;
    return OA_IPC_ENOSYS;
}

long oa_exit_group(int code) {
    (void)code;
    return OA_IPC_ENOSYS;
}

long oa_set_tls(unsigned long tls) {
    (void)tls;
    return OA_IPC_ENOSYS;
}

unsigned long oa_get_tls(void) {
    return 0;
}

long oa_clone(int flags, void (*entry)(void *), void *arg,
              void *stack_top, unsigned long tls) {
    (void)flags;
    (void)entry;
    (void)arg;
    (void)stack_top;
    (void)tls;
    return OA_IPC_ENOSYS;
}

long oa_futex_wait(void *uaddr, unsigned int value) {
    (void)uaddr;
    (void)value;
    return OA_IPC_ENOSYS;
}

long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms) {
    (void)uaddr;
    (void)value;
    (void)timeout_ms;
    return OA_IPC_ENOSYS;
}

long oa_futex_wake(void *uaddr, int count) {
    (void)uaddr;
    (void)count;
    return OA_IPC_ENOSYS;
}

long oa_brk(unsigned long addr) {
    (void)addr;
    return OA_IPC_ENOSYS;
}

long oa_clock_ms(void) {
    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    if (ticks < 0) {
        return ticks;
    }
    return ticks * (long)(1000 / MK_TIMER_HZ);
}

long oa_getcpu(void) {
    return mk_getcpu();
}

long oa_setaffinity(int pid, int cpu) {
    (void)pid;
    (void)cpu;
    return OA_IPC_ENOSYS;
}

long oa_ps(char *buf, unsigned long len) {
    return mk_task_info(buf, len);
}

long oa_poweroff(void) {
    return OA_IPC_ENOSYS;
}

long oa_read_line(char *buf, int max) {
    return mk_console_readline(buf, (unsigned long)max);
}
