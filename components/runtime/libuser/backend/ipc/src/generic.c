/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * libuser IPC backend: generic oa_* implemented on top of mk/fs.
 */

#include "libuser.h"
#include "libuser_fd.h"
#include "mk.h"
#include "fs.h"
#include "fs_ipc.h"
#include "fs_bulk.h"
#include "uthread.h"

#define OA_IPC_EBADF (-9)
#define OA_IPC_ENOSYS (-95)

#define OA_IPC_FD_SLOTS 32
#define OA_IPC_PAGE_SIZE 4096UL

typedef struct {
    int used;
    int fd;
    char path[FS_IPC_MAX_PATH];
    unsigned long cursor;
} oa_ipc_fd_t;

static oa_ipc_fd_t g_ipc_fds[OA_IPC_FD_SLOTS];

static oa_ipc_fd_t *ipc_fd_find(int fd) {
    for (int i = 0; i < OA_IPC_FD_SLOTS; i++) {
        if (g_ipc_fds[i].used && g_ipc_fds[i].fd == fd) {
            return &g_ipc_fds[i];
        }
    }
    return 0;
}

static oa_ipc_fd_t *ipc_fd_slot(int fd) {
    for (int i = 0; i < OA_IPC_FD_SLOTS; i++) {
        if (g_ipc_fds[i].used && g_ipc_fds[i].fd == fd) {
            return &g_ipc_fds[i];
        }
    }
    for (int i = 0; i < OA_IPC_FD_SLOTS; i++) {
        if (!g_ipc_fds[i].used) {
            g_ipc_fds[i].used = 1;
            g_ipc_fds[i].fd = fd;
            g_ipc_fds[i].path[0] = 0;
            g_ipc_fds[i].cursor = 0;
            return &g_ipc_fds[i];
        }
    }
    return 0;
}

static void ipc_fd_untrack(int fd) {
    oa_ipc_fd_t *slot = ipc_fd_find(fd);
    if (slot) {
        slot->used = 0;
        slot->fd = 0;
        slot->path[0] = 0;
        slot->cursor = 0;
    }
}

static void ipc_fd_track(int fd, const char *path, unsigned long cursor) {
    if (fd < FS_FD_FIRST) {
        return;
    }
    oa_ipc_fd_t *slot = ipc_fd_slot(fd);
    if (!slot) {
        return;
    }
    unsigned long i = 0;
    if (path) {
        while (path[i] && i + 1 < sizeof(slot->path)) {
            slot->path[i] = path[i];
            i++;
        }
    }
    slot->path[i] = 0;
    slot->cursor = cursor;
}

static long backend_open(const char *path, int flags, int mode) {
    (void)mode;
    char abs[FS_IPC_MAX_PATH];
    if (fs_abs_path(path, abs, sizeof(abs)) != 0) {
        abs[0] = 0;
    }
    long fd = fs_open(path, flags);
    if (fd >= 0) {
        ipc_fd_track((int)fd, abs, 0);
        oa_fd_bind_native((int)fd);
    }
    return fd;
}

static long backend_close(oa_fd_t *f) {
    int fd = f->fd;
    long rc = fs_close(fd);
    if (rc >= 0) {
        ipc_fd_untrack(fd);
    }
    return rc;
}

static long backend_lseek(oa_fd_t *f, long offset, int whence) {
    return fs_lseek(f->fd, offset, whence);
}

long oa_stat(const char *path, oa_stat_t *st) {
    fs_stat_t info;
    long rc = fs_stat(path, &info);
    if (rc >= 0 && st) {
        st->type = info.type;
        st->size = info.size;
        st->mode = info.mode;
        st->uid = info.uid;
        st->gid = info.gid;
    }
    return rc;
}

long oa_mkdir(const char *path) {
    return fs_mkdir(path);
}

long oa_unlink(const char *path) {
    return fs_unlink(path);
}

long oa_rmdir(const char *path) {
    return fs_rmdir(path);
}

long oa_getdents(int fd, oa_dirent_t *out) {
    if (!out) {
        return OA_IPC_EBADF;
    }
    oa_ipc_fd_t *slot = ipc_fd_find(fd);
    if (!slot || slot->path[0] == 0) {
        return OA_IPC_EBADF;
    }
    fs_dirent_t entry;
    long rc = fs_readdir(slot->path, slot->cursor, &entry);
    if (rc <= 0) {
        return rc;
    }
    slot->cursor++;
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
    return fs_chdir(path);
}

long oa_getcwd(char *buf, unsigned long len) {
    return fs_getcwd(buf, len);
}

static long backend_write_sync(oa_fd_t *f, const void *buf,
                               unsigned long len) {
    int fd = f->fd;
    if (fd == 1 || fd == 2) {
        long rc = mk_console_write_raw(buf, len);
        return rc < 0 ? rc : (long)len;
    }
    if (fd >= FS_FD_FIRST) {
        return fs_bulk_write(fd, buf, len);
    }
    return OA_IPC_EBADF;
}

static long backend_write(oa_fd_t *f, const void *buf, unsigned long len) {
    int fd = f->fd;
    if (fd == 1 || fd == 2) {
        /* Console diagnostics may be emitted from the block/USB service,
         * which the console log writer itself depends on; keep stdout
         * output non-blocking to avoid an IPC cycle. */
        long rc = mk_console_write_async(buf, len);
        return rc < 0 ? rc : (long)len;
    }
    return backend_write_sync(f, buf, len);
}

static long backend_read(oa_fd_t *f, void *buf, unsigned long len) {
    int fd = f->fd;
    if (fd == 0) {
        if (!buf || len == 0) {
            return 0;
        }
        char line[MK_MSG_WORDS * sizeof(unsigned long)];
        unsigned long max = len;
        if (max >= sizeof(line)) {
            max = sizeof(line) - 1;
        }
        long n = mk_console_readline(line, max);
        if (n < 0) {
            return n;
        }
        if ((unsigned long)n > len) {
            n = (long)len;
        }
        memcpy(buf, line, (unsigned long)n);
        if ((unsigned long)n < len) {
            ((char *)buf)[n++] = '\n';
        }
        return n;
    }
    if (fd >= FS_FD_FIRST) {
        return fs_bulk_read(fd, buf, len);
    }
    return OA_IPC_EBADF;
}

long oa_fork(void) {
    long parent_pid = mk_getpid();
    long rc = mk_fork();
    if (rc != 0) {
        return rc;
    }
    (void)fs_ipc_clone_proc((int)parent_pid);
    fs_bulk_reset();
    oa_uthread_reset();
    oa_sig_reset_pending();
    return 0;
}

long oa_execve(const char *path, char *const argv[], char *const envp[]) {
    if (!path || !path[0]) {
        return -22;
    }
    fs_stat_t st;
    long rc = fs_stat(path, &st);
    if (rc < 0) {
        return rc;
    }
    if (st.type != FS_TYPE_FILE || st.size == 0) {
        return -22;
    }
    if (st.size > (unsigned long)(~0UL >> 1)) {
        return -12;
    }
    unsigned long size = (unsigned long)st.size;
    if (size > ~0UL - (OA_IPC_PAGE_SIZE - 1UL)) {
        return -12;
    }
    unsigned long map_size =
        (size + OA_IPC_PAGE_SIZE - 1UL) & ~(OA_IPC_PAGE_SIZE - 1UL);
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    long buf = mk_mmap(0, (long)map_size,
                       OA_PROT_READ | OA_PROT_WRITE, 0, -1, 0);
    if (buf <= 0) {
        (void)fs_close((int)fd);
        return buf < 0 ? buf : -12;
    }
    long total = fs_bulk_read((int)fd, (void *)buf, size);
    (void)fs_close((int)fd);
    if (total <= 0) {
        (void)mk_munmap(buf, (long)map_size);
        return total < 0 ? total : -22;
    }
    rc = mk_exec_replace((const void *)buf, (unsigned long)total, argv, envp);
    if (rc < 0) {
        (void)mk_munmap(buf, (long)map_size);
    }
    return rc;
}

long oa_exec_restore_pending(void) {
    return mk_exec_take();
}

unsigned long oa_exec_fd_cursor(int fd) {
    oa_ipc_fd_t *slot = ipc_fd_find(fd);
    return slot ? slot->cursor : 0;
}

void oa_exec_fd_restore(int fd, const char *path, unsigned long cursor) {
    if (fd < FS_FD_FIRST || !path || !path[0]) {
        return;
    }
    ipc_fd_track(fd, path, cursor);
    oa_fd_bind_native(fd);
}

long oa_mmap(unsigned long len) {
    return mk_mmap(0, (long)len, 0, 0, -1, 0);
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off,
                          int prot) {
    return mk_mmap(0, (long)len, (long)prot, 0, (long)fd, (long)off);
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off,
                            int prot) {
    return mk_mmap(0, (long)len, (long)prot, OA_MAP_SHARED, (long)fd,
                   (long)off);
}

long oa_munmap(void *addr, unsigned long len) {
    return mk_munmap((long)(unsigned long)addr, (long)len);
}

long oa_kill_remote(long pid, long sig) {
    if (pid <= 0 || sig < 0 || sig >= OA_SIGMAX) {
        return -22;
    }
    return mk_kill_sig((int)pid, (int)sig);
}

/* Microkernel clients use the typed libuser/mk APIs rather than raw POSIX
 * syscall numbers; keep the ABI defined for musl's fallback paths. */
long oa_syscall(long nr, long arg) {
    (void)nr;
    (void)arg;
    return OA_IPC_ENOSYS;
}

long oa_syscall3(long nr, long a0, long a1, long a2) {
    (void)nr;
    (void)a0;
    (void)a1;
    (void)a2;
    return OA_IPC_ENOSYS;
}

long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5) {
    (void)nr;
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return OA_IPC_ENOSYS;
}

long oa_tkill(long tid, long sig) {
    if (tid <= 0) {
        return -22;
    }
    if (tid == oa_gettid()) {
        if (sig == 0) {
            return 0;
        }
        return oa_raise((int)sig);
    }
    return OA_IPC_ENOSYS;
}

long oa_sigqueue(long pid, long sig, long value) {
    (void)value;
    return oa_kill(pid, sig);
}

void oa_sig_register_trampoline(unsigned long addr) {
    (void)addr;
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

long oa_sig_remote_take(unsigned long mask, int *sender) {
    long packed = mk_sigtake(mask);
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

static long backend_dup(oa_fd_t *f, int newfd) {
    int fd = f->fd;
    if (newfd < 0) {
        long rc = fs_dup(fd);
        if (rc < 0) {
            return rc;
        }
        oa_ipc_fd_t *src = ipc_fd_find(fd);
        ipc_fd_track((int)rc, src ? src->path : "", src ? src->cursor : 0);
        oa_fd_bind_native((int)rc);
        return rc;
    }
    long rc = fs_dup2(fd, newfd);
    if (rc < 0) {
        return rc;
    }
    oa_ipc_fd_t *src = ipc_fd_find(fd);
    ipc_fd_untrack(newfd);
    ipc_fd_track((int)rc, src ? src->path : "", src ? src->cursor : 0);
    oa_fd_bind_native((int)rc);
    return rc;
}

long oa_wait_nohang(long pid) {
    (void)pid;
    return OA_IPC_ENOSYS;
}

long oa_wait_raw(long pid, int *raw, int nohang) {
    for (;;) {
        int value = 0;
        long rc = mk_wait_raw((int)pid, &value, nohang ? 1 : 0);
        if (rc == -11 && !nohang) {
            mk_yield();
            continue;
        }
        if (rc < 0) {
            return rc;
        }
        if (raw) {
            *raw = value;
        }
        return rc;
    }
}


long oa_mprotect(void *addr, unsigned long len, int prot) {
    return mk_mprotect((long)(unsigned long)addr, (long)len, (long)prot);
}

long oa_msync(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return 0;
}

static long backend_fstat(oa_fd_t *f, oa_stat_t *st) {
    int fd = f->fd;
    if (!st) {
        return OA_IPC_EBADF;
    }
    if (fd >= 0 && fd <= 2) {
        st->type = 5;
        st->size = 0;
        st->mode = 0600;
        st->uid = 0;
        st->gid = 0;
        return 0;
    }
    oa_ipc_fd_t *slot = ipc_fd_find(fd);
    if (!slot || slot->path[0] == 0) {
        return OA_IPC_EBADF;
    }
    fs_stat_t info;
    long rc = fs_stat(slot->path, &info);
    if (rc < 0) {
        return rc;
    }
    st->type = info.type;
    st->size = info.size;
    st->mode = info.mode;
    st->uid = info.uid;
    st->gid = info.gid;
    return 0;
}

long oa_ftruncate(int fd, unsigned long len) {
    return fs_ftruncate(fd, len);
}

long oa_rename(const char *oldpath, const char *newpath) {
    return fs_rename(oldpath, newpath);
}

long oa_symlink(const char *target, const char *linkpath) {
    return fs_symlink(target, linkpath);
}

long oa_link(const char *oldpath, const char *newpath) {
    return fs_link(oldpath, newpath);
}

long oa_readlink(const char *path, char *buf, unsigned long len) {
    return fs_readlink(path, buf, len);
}

long oa_lstat(const char *path, oa_stat_t *st) {
    fs_stat_t info;
    long rc = fs_lstat(path, &info);
    if (rc >= 0 && st) {
        st->type = info.type;
        st->size = info.size;
        st->mode = info.mode;
        st->uid = info.uid;
        st->gid = info.gid;
    }
    return rc;
}

long oa_chmod(const char *path, unsigned int mode) {
    return fs_chmod(path, mode);
}

long oa_fchmod(int fd, unsigned int mode) {
    return fs_fchmod(fd, mode);
}

long oa_chown(const char *path, int uid, int gid) {
    return fs_chown(path, uid, gid);
}

long oa_lchown(const char *path, int uid, int gid) {
    return fs_lchown(path, uid, gid);
}

long oa_fchown(int fd, int uid, int gid) {
    return fs_fchown(fd, uid, gid);
}

static long backend_fsync(oa_fd_t *f) {
    int fd = f->fd;
    if (fd >= 0 && fd <= 2) {
        return 0;
    }
    if (fd < FS_FD_FIRST) {
        return OA_IPC_EBADF;
    }
    return fs_fsync(fd);
}

long oa_getpid(void) {
    return mk_getpid();
}

long oa_getppid(void) {
    return mk_getppid();
}

long oa_getuid(void) {
    return mk_getuid();
}

long oa_geteuid(void) {
    return mk_geteuid();
}

long oa_setuid(long uid) {
    return mk_setuid(uid);
}

long oa_getgid(void) {
    return mk_getgid();
}

long oa_getegid(void) {
    return mk_getegid();
}

long oa_gettid(void) {
    return oa_uthread_gettid();
}

long oa_exit(int code) {
    if (oa_uthread_is_worker()) {
        oa_uthread_exit();
    }
    mk_exit((int)code);
    return 0;
}

long oa_exit_group(int code) {
    mk_exit_group((int)code);
    return 0;
}

long oa_set_tls(unsigned long tls) {
    return oa_uthread_set_tls(tls);
}

unsigned long oa_get_tls(void) {
    return oa_uthread_get_tls();
}

long oa_clone(int flags, void (*entry)(void *), void *arg,
              void *stack_top, unsigned long tls) {
    return oa_uthread_clone(flags, entry, arg, stack_top, tls);
}

long oa_clone_tid(int flags, void (*entry)(void *), void *arg,
                  void *stack_top, unsigned long tls, int *ptid) {
    (void)ptid;
    return oa_uthread_clone(flags, entry, arg, stack_top, tls);
}

long oa_yield(void) {
    return 0;
}

long oa_thread_interrupt(long tid) {
    (void)tid;
    return -OA_IPC_ENOSYS;
}

long oa_futex_wait(void *uaddr, unsigned int value, int priv) {
    (void)priv;
    return oa_uthread_futex_wait(uaddr, value);
}

long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms, int priv) {
    (void)priv;
    return oa_uthread_futex_wait_timeout(uaddr, value, timeout_ms);
}

long oa_futex_wake(void *uaddr, int count, int priv) {
    (void)priv;
    return oa_uthread_futex_wake(uaddr, count);
}

long oa_brk(unsigned long addr) {
    return mk_brk(addr);
}

long oa_sleep_ms(unsigned long ms) {
    return oa_uthread_sleep_ms(ms);
}

long oa_clock_ms(void) {
    return mk_monotonic_ms();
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
    return mk_poweroff();
}

long oa_read_line(char *buf, int max) {
    return mk_console_readline(buf, (unsigned long)max);
}

const oa_fd_ops_t oa_backend_fd_ops = {
    .open = backend_open,
    .read = backend_read,
    .write = backend_write,
    .write_sync = backend_write_sync,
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
