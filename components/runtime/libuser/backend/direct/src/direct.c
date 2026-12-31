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
#include "libuser_fd.h"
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
extern int vfs_rmdir(int pid, const char *path) __attribute__((weak));
extern int vfs_dup(int src_pid, int dst_pid, int fd)
    __attribute__((weak));
extern int vfs_dup2(int pid, int src, int dst) __attribute__((weak));
extern int vfs_ftruncate(int pid, int fd, unsigned long size)
    __attribute__((weak));
extern int vfs_rename(int pid, const char *oldpath, const char *newpath)
    __attribute__((weak));
extern long vfs_readdir(int pid, int fd, void *out)
    __attribute__((weak));
extern int vfs_symlink(int pid, const char *target, const char *linkpath)
    __attribute__((weak));
extern int vfs_link(int pid, const char *oldpath, const char *newpath)
    __attribute__((weak));
extern int vfs_readlink(int pid, const char *path, char *buf,
                        unsigned long len) __attribute__((weak));
extern int vfs_lstat(int pid, const char *path, void *out)
    __attribute__((weak));
extern int vfs_chmod(int pid, const char *path, unsigned int mode)
    __attribute__((weak));
extern int vfs_fchmod(int pid, int fd, unsigned int mode)
    __attribute__((weak));
extern int vfs_chown(int pid, const char *path, int uid, int gid)
    __attribute__((weak));
extern int vfs_lchown(int pid, const char *path, int uid, int gid)
    __attribute__((weak));
extern int vfs_fsync(int pid, int fd) __attribute__((weak));
extern int vfs_fchown(int pid, int fd, int uid, int gid)
    __attribute__((weak));

#define OA_DIRECT_ENOSYS (-95)
#define OA_DIRECT_EBADF (-9)

static long backend_open(const char *path, int flags, int mode) {
    (void)mode;
    if (direct_vfs_ensure() != 0 || !vfs_open) {
        return OA_DIRECT_ENOSYS;
    }
    long fd = vfs_open(VFS_DIRECT_OWNER, path, flags);
    if (fd >= 0) {
        oa_fd_bind_native((int)fd);
    }
    return fd;
}

static long backend_close(oa_fd_t *f) {
    if (direct_vfs_ensure() != 0 || !vfs_close) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_close(VFS_DIRECT_OWNER, f->fd);
}

static long backend_lseek(oa_fd_t *f, long offset, int whence) {
    if (direct_vfs_ensure() != 0 || !vfs_seek) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_seek(VFS_DIRECT_OWNER, f->fd, offset, whence);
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

long oa_rmdir(const char *path) {
    if (direct_vfs_ensure() != 0 || !vfs_rmdir) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_rmdir(VFS_DIRECT_OWNER, path);
}

long oa_getdents(int fd, oa_dirent_t *out) {
    if (!out || direct_vfs_ensure() != 0 || !vfs_readdir) {
        return OA_DIRECT_ENOSYS;
    }
    struct {
        int type;
        char name[32];
    } entry;
    long rc = vfs_readdir(VFS_DIRECT_OWNER, fd, (void *)&entry);
    if (rc <= 0) {
        return rc;
    }
    out->type = entry.type;
    unsigned long i = 0;
    while (entry.name[i] && i + 1 < sizeof(out->name)) {
        out->name[i] = entry.name[i];
        i++;
    }
    out->name[i] = 0;
    return 1;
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

static long backend_write(oa_fd_t *f, const void *buf, unsigned long len) {
    int fd = f->fd;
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

static long backend_read(oa_fd_t *f, void *buf, unsigned long len) {
    int fd = f->fd;
    if (fd >= 3 && vfs_read) {
        if (direct_vfs_ensure() != 0) {
            return OA_DIRECT_ENOSYS;
        }
        return vfs_read(VFS_DIRECT_OWNER, fd, buf, len);
    }
    return OA_DIRECT_ENOSYS;
}

long oa_fork(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_execve(const char *path, char *const argv[], char *const envp[]) {
    (void)path;
    (void)argv;
    (void)envp;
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

long oa_kill_remote(long pid, long sig) {
    (void)pid;
    (void)sig;
    return OA_DIRECT_ENOSYS;
}

long oa_setpgid(long pid, long pgid) {
    (void)pid;
    (void)pgid;
    return 0;
}

long oa_getpgid(long pid) {
    (void)pid;
    return oa_getpid();
}

long oa_setsid(void) {
    return oa_getpid();
}

long oa_getsid(long pid) {
    (void)pid;
    return oa_getpid();
}

long oa_exec_restore_pending(void) {
    return 0;
}

unsigned long oa_exec_fd_cursor(int fd) {
    (void)fd;
    return 0;
}

void oa_exec_fd_restore(int fd, const char *path, unsigned long cursor) {
    (void)fd;
    (void)path;
    (void)cursor;
}

long oa_sig_remote_take(unsigned long mask, int *sender) {
    (void)mask;
    (void)sender;
    return 0;
}

static long backend_dup(oa_fd_t *f, int newfd) {
    long rc;
    if (newfd < 0) {
        if (direct_vfs_ensure() != 0 || !vfs_dup) {
            return OA_DIRECT_ENOSYS;
        }
        rc = vfs_dup(VFS_DIRECT_OWNER, VFS_DIRECT_OWNER, f->fd);
    } else {
        if (direct_vfs_ensure() != 0 || !vfs_dup2) {
            return OA_DIRECT_ENOSYS;
        }
        rc = vfs_dup2(VFS_DIRECT_OWNER, f->fd, newfd);
    }
    if (rc >= 0) {
        oa_fd_bind_native((int)rc);
    }
    return rc;
}

long oa_wait_nohang(long pid) {
    (void)pid;
    return OA_DIRECT_ENOSYS;
}

long oa_wait_raw(long pid, int *raw, int nohang) {
    (void)pid;
    (void)raw;
    (void)nohang;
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

static long backend_fstat(oa_fd_t *f, oa_stat_t *st) {
    if (direct_vfs_ensure() != 0 || !vfs_fstat) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_fstat(VFS_DIRECT_OWNER, f->fd, st);
}

long oa_ftruncate(int fd, unsigned long len) {
    if (direct_vfs_ensure() != 0 || !vfs_ftruncate) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_ftruncate(VFS_DIRECT_OWNER, fd, len);
}

long oa_rename(const char *oldpath, const char *newpath) {
    if (direct_vfs_ensure() != 0 || !vfs_rename) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_rename(VFS_DIRECT_OWNER, oldpath, newpath);
}

long oa_symlink(const char *target, const char *linkpath) {
    if (direct_vfs_ensure() != 0 || !vfs_symlink) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_symlink(VFS_DIRECT_OWNER, target, linkpath);
}

long oa_link(const char *oldpath, const char *newpath) {
    if (direct_vfs_ensure() != 0 || !vfs_link) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_link(VFS_DIRECT_OWNER, oldpath, newpath);
}

long oa_readlink(const char *path, char *buf, unsigned long len) {
    if (direct_vfs_ensure() != 0 || !vfs_readlink) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_readlink(VFS_DIRECT_OWNER, path, buf, len);
}

long oa_lstat(const char *path, oa_stat_t *st) {
    if (direct_vfs_ensure() != 0 || !vfs_lstat || !st) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_lstat(VFS_DIRECT_OWNER, path, st);
}

long oa_chmod(const char *path, unsigned int mode) {
    if (direct_vfs_ensure() != 0 || !vfs_chmod) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_chmod(VFS_DIRECT_OWNER, path, mode);
}

long oa_fchmod(int fd, unsigned int mode) {
    if (direct_vfs_ensure() != 0 || !vfs_fchmod) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_fchmod(VFS_DIRECT_OWNER, fd, mode);
}

long oa_chown(const char *path, int uid, int gid) {
    if (direct_vfs_ensure() != 0 || !vfs_chown) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_chown(VFS_DIRECT_OWNER, path, uid, gid);
}

long oa_lchown(const char *path, int uid, int gid) {
    if (direct_vfs_ensure() != 0 || !vfs_lchown) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_lchown(VFS_DIRECT_OWNER, path, uid, gid);
}

long oa_fchown(int fd, int uid, int gid) {
    if (direct_vfs_ensure() != 0 || !vfs_fchown) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_fchown(VFS_DIRECT_OWNER, fd, uid, gid);
}

static long backend_fsync(oa_fd_t *f) {
    if (direct_vfs_ensure() != 0 || !vfs_fsync) {
        return OA_DIRECT_ENOSYS;
    }
    return vfs_fsync(VFS_DIRECT_OWNER, f->fd);
}

long oa_getpid(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_getppid(void) {
    return 0;
}

/* direct/unikernel has no process isolation: single-user logical mode. */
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

long oa_clone_tid(int flags, void (*entry)(void *), void *arg,
                  void *stack_top, unsigned long tls, int *ptid) {
    (void)ptid;
    return oa_clone(flags, entry, arg, stack_top, tls);
}

long oa_yield(void) {
    return 0;
}

long oa_thread_interrupt(long tid) {
    (void)tid;
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wait(void *uaddr, unsigned int value, int priv) {
    (void)uaddr;
    (void)value;
    (void)priv;
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms, int priv) {
    (void)uaddr;
    (void)value;
    (void)timeout_ms;
    (void)priv;
    return OA_DIRECT_ENOSYS;
}

long oa_futex_wake(void *uaddr, int count, int priv) {
    (void)uaddr;
    (void)count;
    (void)priv;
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

void cpu_poweroff(void) __attribute__((weak));

long oa_poweroff(void) {
    if (cpu_poweroff) {
        cpu_poweroff();
        return 0;
    }
    return OA_DIRECT_ENOSYS;
}

long oa_read_line(char *buf, int max) {
    (void)buf;
    (void)max;
    return OA_DIRECT_ENOSYS;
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

long oa_set_euid_sync(long uid) {
    (void)uid;
    return 0;
}

long oa_set_sched_priority(long target, long priority) {
    (void)target;
    (void)priority;
    return 0;
}

void oa_nocldwait_sync(int on) {
    (void)on;
}
