/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * libuser direct backend: unikernel apps run in the kernel address space and
 * call kernel services directly.  Unsupported POSIX operations return
 * -ENOSYS instead of pretending to work.
 */

#include "libuser.h"
#include "serial.h"
#include "direct_vfs.h"

extern int vfs_open(int pid, const char *path, int flags) __attribute__((weak));
extern long vfs_read(int pid, int fd, void *buf, unsigned long len)
    __attribute__((weak));
extern long vfs_write(int pid, int fd, const void *buf, unsigned long len)
    __attribute__((weak));
extern long vfs_seek(int pid, int fd, long offset, int whence)
    __attribute__((weak));
extern int vfs_close(int pid, int fd) __attribute__((weak));
extern int vfs_stat(int pid, const char *path, void *out)
    __attribute__((weak));
extern int vfs_fstat(int pid, int fd, void *out) __attribute__((weak));
extern int vfs_mkdir(int pid, const char *path) __attribute__((weak));
extern int vfs_unlink(int pid, const char *path) __attribute__((weak));
extern int vfs_chdir(int pid, const char *path) __attribute__((weak));
extern int vfs_getcwd(int pid, char *buf, unsigned long len)
    __attribute__((weak));

#define OA_DIRECT_ENOSYS (-95)
#define OA_DIRECT_EBADF (-9)

long oa_open(const char *path, int flags, int mode) {
    (void)mode;
    if (direct_vfs_ensure() != 0 || !vfs_open) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_open(VFS_DIRECT_OWNER, path, flags);
}

long oa_close(int fd) {
    if (direct_vfs_ensure() != 0 || !vfs_close) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_close(VFS_DIRECT_OWNER, fd);
}

long oa_lseek(int fd, long offset, int whence) {
    if (direct_vfs_ensure() != 0 || !vfs_seek) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_seek(VFS_DIRECT_OWNER, fd, offset, whence);
}

long oa_stat(const char *path, oa_stat_t *st) {
    if (direct_vfs_ensure() != 0 || !vfs_stat) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_stat(VFS_DIRECT_OWNER, path, st);
}

long oa_mkdir(const char *path) {
    if (direct_vfs_ensure() != 0 || !vfs_mkdir) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_mkdir(VFS_DIRECT_OWNER, path);
}

long oa_unlink(const char *path) {
    if (direct_vfs_ensure() != 0 || !vfs_unlink) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_unlink(VFS_DIRECT_OWNER, path);
}

long oa_chdir(const char *path) {
    if (direct_vfs_ensure() != 0 || !vfs_chdir) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_chdir(VFS_DIRECT_OWNER, path);
}

long oa_getcwd(char *buf, unsigned long len) {
    if (direct_vfs_ensure() != 0 || !vfs_getcwd) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_getcwd(VFS_DIRECT_OWNER, buf, len);
}

long oa_write(int fd, const void *buf, unsigned long len) {
    if (fd >= 3) {
        if (direct_vfs_ensure() != 0) {
            return OA_DIRECT_ENOSYS;
        }
        return vfs_write ? vfs_write(VFS_DIRECT_OWNER, fd, buf, len)
                         : OA_DIRECT_ENOSYS;
    }
    if (fd != 1 && fd != 2) {
        return OA_DIRECT_EBADF;
    }
    const char *p = (const char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        oa_serial_putc(p[i]);
    }
    return (long)len;
}

long oa_read(int fd, void *buf, unsigned long len) {
    if (fd >= 3 && vfs_read) {
        if (direct_vfs_ensure() != 0) {
            return OA_DIRECT_ENOSYS;
        }
        return vfs_read(VFS_DIRECT_OWNER, fd, buf, len);
    }
    return OA_DIRECT_ENOSYS;
}

long oa_pipe(int fds[2]) {
    (void)fds;
    return OA_DIRECT_ENOSYS;
}

long oa_fork(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_mmap(unsigned long len) {
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_munmap(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_kill(long pid, long sig) {
    (void)pid;
    (void)sig;
    return OA_DIRECT_ENOSYS;
}

long oa_dup(int fd) {
    (void)fd;
    return OA_DIRECT_ENOSYS;
}

long oa_dup2(int oldfd, int newfd) {
    (void)oldfd;
    (void)newfd;
    return OA_DIRECT_ENOSYS;
}

long oa_wait_nohang(long pid) {
    (void)pid;
    return OA_DIRECT_ENOSYS;
}

long oa_signal(int sig, oa_sighandler_t handler) {
    (void)sig;
    (void)handler;
    return OA_DIRECT_ENOSYS;
}

long oa_sigprocmask(int how, unsigned int mask) {
    (void)how;
    (void)mask;
    return OA_DIRECT_ENOSYS;
}

long oa_mprotect(void *addr, unsigned long len, int prot) {
    (void)addr;
    (void)len;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_msync(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_fstat(int fd, oa_stat_t *st) {
    if (direct_vfs_ensure() != 0 || !vfs_fstat) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_fstat(VFS_DIRECT_OWNER, fd, st);
}

long oa_ftruncate(int fd, unsigned long len) {
    (void)fd;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_rename(const char *oldpath, const char *newpath) {
    (void)oldpath;
    (void)newpath;
    return OA_DIRECT_ENOSYS;
}

long oa_getpid(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_gettid(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_exit(int code) {
    (void)code;
    return OA_DIRECT_ENOSYS;
}

long oa_exit_group(int code) {
    (void)code;
    return OA_DIRECT_ENOSYS;
}

long oa_set_tls(unsigned long tls) {
    (void)tls;
    return OA_DIRECT_ENOSYS;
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
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wait(void *uaddr, unsigned int value) {
    (void)uaddr;
    (void)value;
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms) {
    (void)uaddr;
    (void)value;
    (void)timeout_ms;
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wake(void *uaddr, int count) {
    (void)uaddr;
    (void)count;
    return OA_DIRECT_ENOSYS;
}

long oa_brk(unsigned long addr) {
    (void)addr;
    return OA_DIRECT_ENOSYS;
}

long oa_sleep_ms(unsigned long ms) {
    (void)ms;
    return 0;
}

long oa_clock_ms(void) {
    return 0;
}

long oa_getcpu(void) {
    return 0;
}

long oa_setaffinity(int pid, int cpu) {
    (void)pid;
    (void)cpu;
    return OA_DIRECT_ENOSYS;
}

long oa_ps(char *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_poweroff(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_read_line(char *buf, int max) {
    (void)buf;
    (void)max;
    return OA_DIRECT_ENOSYS;
}
