/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * musl syscall group: files, descriptors, path/stat, poll/select/epoll.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

static long stat_from_oa(struct stat *st, const oa_stat_t *oa) {
    if (!st || !oa) {
        return -EINVAL;
    }
    memset(st, 0, sizeof(*st));
    unsigned int default_mode =
        oa->type == 2 ? 0755U : (oa->type == 3 ? 0777U : 0644U);
    unsigned int mode = oa->mode ? oa->mode : default_mode;
    st->st_mode = (oa->type == 2
                       ? S_IFDIR
                       : (oa->type == 3 ? S_IFLNK : S_IFREG)) |
                  (mode & 07777U);
    st->st_dev = 1;
    st->st_ino = 1;
    st->st_nlink = oa->type == 2 ? 2 : 1;
    st->st_uid = oa->uid;
    st->st_gid = oa->gid;
    st->st_size = (off_t)oa->size;
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((oa->size + 511UL) / 512UL);
    return 0;
}

#define OA_MUSL_MAX_FD 64
#define OA_MUSL_PATH_MAX 128
typedef struct {
    unsigned char used;
    unsigned char cloexec;
    unsigned long flags;
    char path[OA_MUSL_PATH_MAX];
} oa_musl_fd_meta_t;

static oa_musl_fd_meta_t g_musl_fd_meta[OA_MUSL_MAX_FD];
static int g_musl_fd_ready;

static void musl_fd_meta_init(void) {
    if (g_musl_fd_ready) {
        return;
    }
    g_musl_fd_ready = 1;
    g_musl_fd_meta[0].used = 1;
    g_musl_fd_meta[0].flags = 0;
    g_musl_fd_meta[1].used = 1;
    g_musl_fd_meta[1].flags = 1;
    g_musl_fd_meta[2].used = 1;
    g_musl_fd_meta[2].flags = 1;
}

static unsigned long musl_status_flags(int flags) {
    unsigned long out = (unsigned long)flags & 3UL;
#ifdef O_APPEND
    if (flags & O_APPEND) {
        out |= (unsigned long)O_APPEND;
    }
#endif
#ifdef O_NONBLOCK
    if (flags & O_NONBLOCK) {
        out |= (unsigned long)O_NONBLOCK;
    }
#endif
    return out;
}

static void musl_fd_meta_set(int fd, int flags, int cloexec,
                             const char *path) {
    musl_fd_meta_init();
    if (fd < 0 || fd >= OA_MUSL_MAX_FD) {
        return;
    }
    oa_musl_fd_meta_t *meta = &g_musl_fd_meta[fd];
    memset(meta, 0, sizeof(*meta));
    meta->used = 1;
    meta->flags = musl_status_flags(flags);
    meta->cloexec = cloexec ? 1 : 0;
    if (path) {
        unsigned long n = 0;
        while (path[n] && n + 1 < sizeof(meta->path)) {
            meta->path[n] = path[n];
            n++;
        }
        meta->path[n] = 0;
    }
}

static void musl_fd_meta_copy(int oldfd, int newfd, int cloexec) {
    musl_fd_meta_init();
    if (newfd < 0 || newfd >= OA_MUSL_MAX_FD) {
        return;
    }
    if (oldfd >= 0 && oldfd < OA_MUSL_MAX_FD && g_musl_fd_meta[oldfd].used) {
        g_musl_fd_meta[newfd] = g_musl_fd_meta[oldfd];
    } else {
        memset(&g_musl_fd_meta[newfd], 0, sizeof(g_musl_fd_meta[newfd]));
        g_musl_fd_meta[newfd].used = 1;
    }
    g_musl_fd_meta[newfd].cloexec = cloexec ? 1 : 0;
}

static void musl_fd_meta_clear(int fd) {
    musl_fd_meta_init();
    if (fd >= 0 && fd < OA_MUSL_MAX_FD) {
        memset(&g_musl_fd_meta[fd], 0, sizeof(g_musl_fd_meta[fd]));
    }
}

static int musl_fd_valid(int fd) {
    if (fd < 0) {
        return 0;
    }
    if (fd <= 2 || oa_pipe_is_fd(fd)) {
        return 1;
    }
    oa_stat_t st;
    return oa_fstat(fd, &st) == 0;
}

static int musl_fd_is_cloexec(int fd) {
    musl_fd_meta_init();
    if (fd >= 0 && fd < OA_MUSL_MAX_FD && g_musl_fd_meta[fd].used) {
        return g_musl_fd_meta[fd].cloexec ? 1 : 0;
    }
    return 0;
}

static int musl_path_join(const char *base, const char *path,
                          char *out, unsigned long cap) {
    if (!base || !path || !out || cap < 2) {
        return -EINVAL;
    }
    if (path[0] == '/') {
        unsigned long n = 0;
        while (path[n] && n + 1 < cap) {
            out[n] = path[n];
            n++;
        }
        if (path[n]) {
            return -ENAMETOOLONG;
        }
        out[n] = 0;
        return 0;
    }
    unsigned long blen = 0;
    while (base[blen]) {
        blen++;
    }
    unsigned long plen = 0;
    while (path[plen]) {
        plen++;
    }
    int need_slash = !(blen == 1 && base[0] == '/');
    if (blen + (need_slash ? 1UL : 0UL) + plen + 1 > cap) {
        return -ENAMETOOLONG;
    }
    unsigned long pos = 0;
    for (unsigned long i = 0; i < blen; i++) {
        out[pos++] = base[i];
    }
    if (need_slash) {
        out[pos++] = '/';
    }
    for (unsigned long i = 0; i < plen; i++) {
        out[pos++] = path[i];
    }
    out[pos] = 0;
    return 0;
}

static int musl_at_resolve(int dirfd, const char *path,
                           char *out, unsigned long cap) {
    if (!path || !path[0] || !out || cap < 2) {
        return -EINVAL;
    }
    if (path[0] == '/') {
        return musl_path_join("/", path, out, cap);
    }
    if (dirfd == AT_FDCWD) {
        char cwd[OA_MUSL_PATH_MAX];
        if (oa_getcwd(cwd, sizeof(cwd)) < 0) {
            return -EINVAL;
        }
        return musl_path_join(cwd, path, out, cap);
    }
    musl_fd_meta_init();
    if (dirfd < 0 || dirfd >= OA_MUSL_MAX_FD ||
        !g_musl_fd_meta[dirfd].used) {
        return -EBADF;
    }
    if (!g_musl_fd_meta[dirfd].path[0]) {
        return -ENOTDIR;
    }
    return musl_path_join(g_musl_fd_meta[dirfd].path, path, out, cap);
}

static long musl_do_openat(int dirfd, const char *path, int flags, int mode) {
    char abs[OA_MUSL_PATH_MAX];
    int rc = musl_at_resolve(dirfd, path, abs, sizeof(abs));
    if (rc != 0) {
        return rc;
    }
    long fd = oa_open(abs, flags, mode);
    if (fd >= 0) {
        musl_fd_meta_set((int)fd, flags, (flags & O_CLOEXEC) != 0, abs);
    }
    return fd;
}

static long musl_fcntl_dup(int fd, int arg, int cloexec) {
    if (arg < 0) {
        return -EINVAL;
    }
    if (arg <= 3) {
        long rc = oa_dup(fd);
        if (rc >= 0) {
            musl_fd_meta_copy(fd, (int)rc, cloexec);
        }
        return rc;
    }
    if (arg >= OA_MUSL_MAX_FD) {
        return -EMFILE;
    }
    for (int cand = arg; cand < OA_MUSL_MAX_FD; cand++) {
        if (musl_fd_valid(cand)) {
            continue;
        }
        long rc = oa_dup2(fd, cand);
        if (rc >= 0) {
            musl_fd_meta_copy(fd, (int)rc, cloexec);
        }
        return rc;
    }
    return -EMFILE;
}

static long musl_iov_at(int fd, const struct iovec *iov, int count,
                        long long off, int write) {
    if (!iov || count < 0 || count > 1024) {
        return -EINVAL;
    }
    if (off < 0) {
        return -EINVAL;
    }
    long saved = oa_lseek(fd, 0, SEEK_CUR);
    if (saved < 0) {
        return saved;
    }
    long total = 0;
    for (int i = 0; i < count; i++) {
        if ((long)iov[i].iov_len < 0) {
            total = total > 0 ? total : -EINVAL;
            break;
        }
        if (iov[i].iov_len == 0 || !iov[i].iov_base) {
            continue;
        }
        if (oa_lseek(fd, (long)(off + total), SEEK_SET) < 0) {
            total = total > 0 ? total : -EINVAL;
            break;
        }
        long rc = write ? oa_write(fd, iov[i].iov_base,
                                   (unsigned long)iov[i].iov_len)
                        : oa_read(fd, iov[i].iov_base,
                                  (unsigned long)iov[i].iov_len);
        if (rc < 0) {
            total = total > 0 ? total : rc;
            break;
        }
        total += rc;
        if ((unsigned long)rc < iov[i].iov_len) {
            break;
        }
    }
    (void)oa_lseek(fd, saved, SEEK_SET);
    return total;
}

static long musl_copy_range(int in_fd, long long in_off, int in_has_off,
                            int out_fd, long long out_off, int out_has_off,
                            unsigned long len) {
    if (len == 0) {
        return 0;
    }
    if (in_has_off && in_off < 0) {
        return -EINVAL;
    }
    if (out_has_off && out_off < 0) {
        return -EINVAL;
    }
    long saved_in = -1;
    long saved_out = -1;
    if (in_has_off) {
        saved_in = oa_lseek(in_fd, 0, SEEK_CUR);
        if (saved_in < 0) {
            return saved_in;
        }
        long rc = oa_lseek(in_fd, (long)in_off, SEEK_SET);
        if (rc < 0) {
            return rc;
        }
    }
    if (out_has_off) {
        saved_out = oa_lseek(out_fd, 0, SEEK_CUR);
        if (saved_out < 0) {
            if (saved_in >= 0) {
                (void)oa_lseek(in_fd, saved_in, SEEK_SET);
            }
            return saved_out;
        }
        long rc = oa_lseek(out_fd, (long)out_off, SEEK_SET);
        if (rc < 0) {
            if (saved_in >= 0) {
                (void)oa_lseek(in_fd, saved_in, SEEK_SET);
            }
            return rc;
        }
    }
    unsigned char buf[256];
    unsigned long total = 0;
    long rc = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > sizeof(buf)) {
            want = sizeof(buf);
        }
        rc = oa_read(in_fd, buf, want);
        if (rc <= 0) {
            break;
        }
        unsigned long done = 0;
        while (done < (unsigned long)rc) {
            long wrc = oa_write(out_fd, buf + done,
                                (unsigned long)rc - done);
            if (wrc <= 0) {
                rc = wrc;
                goto done;
            }
            done += (unsigned long)wrc;
        }
        total += (unsigned long)rc;
    }
done:
    if (saved_in >= 0) {
        (void)oa_lseek(in_fd, saved_in, SEEK_SET);
    }
    if (saved_out >= 0) {
        (void)oa_lseek(out_fd, saved_out, SEEK_SET);
    }
    return total > 0 ? (long)total : rc;
}


long musl_sys_fs(long nr, long a0, long a1, long a2, long a3,
                 long a4, long a5) {
    switch (nr) {
    case SYS_read:
        return oa_read((int)a0, (void *)a1, (unsigned long)a2);
    case SYS_write:
        return oa_write((int)a0, (const void *)a1, (unsigned long)a2);
    case SYS_openat:
        return musl_do_openat((int)a0, (const char *)a1,
                              (int)a2, (int)a3);
    case SYS_close: {
        long rc = oa_close((int)a0);
        if (rc == 0) {
            musl_fd_meta_clear((int)a0);
        }
        return rc;
    }
    case SYS_lseek:
        return oa_lseek((int)a0, (long)a1, (int)a2);
    case SYS_fstat: {
        oa_stat_t st;
        long rc = oa_fstat((int)a0, &st);
        if (rc < 0) {
            return rc;
        }
        return stat_from_oa((struct stat *)a1, &st);
    }
    case SYS_newfstatat: {
        oa_stat_t st;
        const char *path = (const char *)a1;
        long rc;
        if (!path) {
            return -EFAULT;
        }
        if (path[0] == 0 && (int)a0 >= 0) {
            rc = oa_fstat((int)a0, &st);
        } else {
            char abs[OA_MUSL_PATH_MAX];
            rc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
            if (rc != 0) {
                return rc;
            }
            if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
                rc = oa_lstat(abs, &st);
            } else {
                rc = oa_stat(abs, &st);
            }
        }
        if (rc < 0) {
            return rc;
        }
        return stat_from_oa((struct stat *)a2, &st);
    }
    case SYS_statx: {
        int dirfd = (int)a0;
        const char *path = (const char *)a1;
        int flags = (int)a2;
        void *out = (void *)(unsigned long)a4;
        if (!out) {
            return -EFAULT;
        }
        oa_stat_t st;
        long rc;
        if (!path) {
            return -EFAULT;
        }
        if (path[0] == 0 && dirfd >= 0) {
            rc = oa_fstat(dirfd, &st);
        } else {
            char abs[OA_MUSL_PATH_MAX];
            rc = musl_at_resolve(dirfd, path, abs, sizeof(abs));
            if (rc != 0) {
                return rc;
            }
            if ((flags & AT_SYMLINK_NOFOLLOW) != 0) {
                rc = oa_lstat(abs, &st);
            } else {
                rc = oa_stat(abs, &st);
            }
        }
        if (rc < 0) {
            return rc;
        }
        struct {
            unsigned int mask;
            unsigned int blksize;
            unsigned long long attributes;
            unsigned int nlink;
            unsigned int uid;
            unsigned int gid;
            unsigned short mode;
            unsigned short pad1;
            unsigned long long ino;
            unsigned long long size;
            unsigned long long blocks;
            unsigned long long attributes_mask;
            struct {
                long long tv_sec;
                unsigned int tv_nsec;
                int pad;
            } atime, btime, ctime, mtime;
            unsigned int rdev_major;
            unsigned int rdev_minor;
            unsigned int dev_major;
            unsigned int dev_minor;
            unsigned long long spare[14];
        } stx;
        memset(&stx, 0, sizeof(stx));
        stx.mask = 0x7ffU;
        stx.blksize = 4096U;
        stx.nlink = 1U;
        stx.ino = 1ULL;
        stx.size = st.size;
        stx.blocks = (st.size + 511UL) / 512UL;
        unsigned int default_mode =
            st.type == 2 ? 0755U : (st.type == 3 ? 0777U : 0644U);
        unsigned int mode = st.mode ? st.mode : default_mode;
        stx.mode = (unsigned short)((st.type == 2
                                         ? S_IFDIR
                                         : (st.type == 3 ? S_IFLNK : S_IFREG)) |
                                    (mode & 07777U));
        stx.uid = st.uid;
        stx.gid = st.gid;
        memcpy(out, &stx, sizeof(stx));
        return 0;
    }
    case SYS_getdents64: {
        int fd = (int)a0;
        unsigned char *buf = (unsigned char *)a1;
        long len = a2;
        if (!buf || len <= 0) {
            return -EINVAL;
        }
        long total = 0;
        unsigned long long ino = 1;
        while (total + 24 <= len) {
            oa_dirent_t de;
            long rc = oa_getdents(fd, &de);
            if (rc < 0) {
                return total > 0 ? total : rc;
            }
            if (rc == 0) {
                break;
            }
            unsigned long n = 0;
            while (n < sizeof(de.name) && de.name[n]) {
                n++;
            }
            unsigned long reclen = (19UL + n + 1UL + 7UL) & ~7UL;
            if (total + (long)reclen > len) {
                if (total == 0) {
                    return -EINVAL;
                }
                break;
            }
            unsigned char *p = buf + total;
            memset(p, 0, reclen);
            unsigned long long entry_ino = ino++;
            for (int i = 0; i < 8; i++) {
                p[i] = (unsigned char)(entry_ino >> (i * 8));
            }
            long long off = total + (long long)reclen;
            for (int i = 0; i < 8; i++) {
                p[8 + i] = (unsigned char)((unsigned long long)off >> (i * 8));
            }
            p[16] = (unsigned char)(reclen & 0xff);
            p[17] = (unsigned char)((reclen >> 8) & 0xff);
            p[18] = de.type == 2 ? 4 : (de.type == 1 ? 8 : 0);
            memcpy(p + 19, de.name, n);
            total += (long)reclen;
        }
        return total;
    }
    case SYS_getcwd: {
        char *buf = (char *)a0;
        long rc = oa_getcwd(buf, (unsigned long)a1);
        if (rc < 0) {
            return rc;
        }
        if (!buf) {
            return -EFAULT;
        }
        return (long)strlen(buf) + 1;
    }
    case SYS_chdir:
        return oa_chdir((const char *)a0);
    case SYS_mkdirat: {
        char abs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a0, (const char *)a1, abs, sizeof(abs));
        if (rc != 0) {
            return rc;
        }
        return oa_mkdir(abs);
    }
    case SYS_unlinkat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        char abs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (rc != 0) {
            return rc;
        }
#ifdef AT_REMOVEDIR
        if ((a2 & AT_REMOVEDIR) != 0) {
            return oa_rmdir(abs);
        }
#endif
        return oa_unlink(abs);
    }
    case SYS_dup: {
        long rc = oa_dup((int)a0);
        if (rc >= 0) {
            musl_fd_meta_copy((int)a0, (int)rc, 0);
        }
        return rc;
    }
    case SYS_dup3: {
        int oldfd = (int)a0;
        int newfd = (int)a1;
        if (oldfd == newfd) {
            return -EINVAL;
        }
        long rc = oa_dup2(oldfd, newfd);
        if (rc >= 0) {
            musl_fd_meta_copy(oldfd, (int)rc, (a2 & O_CLOEXEC) != 0);
        }
        return rc;
    }
    case SYS_fcntl: {
        int fd = (int)a0;
        int cmd = (int)a1;
        long arg = a2;
        if (!musl_fd_valid(fd)) {
            return -EBADF;
        }
        musl_fd_meta_init();
        switch (cmd) {
        case F_GETFD:
            return musl_fd_is_cloexec(fd);
        case F_SETFD:
            if (fd < OA_MUSL_MAX_FD) {
                g_musl_fd_meta[fd].used = 1;
                g_musl_fd_meta[fd].cloexec =
                    (arg & 1L) ? 1 : 0;
            }
            return 0;
        case F_GETFL:
            if (fd < OA_MUSL_MAX_FD && g_musl_fd_meta[fd].used) {
                return (long)g_musl_fd_meta[fd].flags;
            }
            return 0;
        case F_SETFL: {
            unsigned long status = musl_status_flags((int)arg);
            if (fd < OA_MUSL_MAX_FD) {
                g_musl_fd_meta[fd].used = 1;
                unsigned long old =
                    g_musl_fd_meta[fd].flags & 3UL;
                g_musl_fd_meta[fd].flags = old | status;
            }
            return 0;
        }
        case F_DUPFD:
            return musl_fcntl_dup(fd, (int)arg, 0);
#ifdef F_DUPFD_CLOEXEC
        case F_DUPFD_CLOEXEC:
            return musl_fcntl_dup(fd, (int)arg, 1);
#endif
#ifdef F_GETLK
        case F_GETLK: {
            struct flock *fl = (struct flock *)(unsigned long)arg;
            if (!fl) {
                return -EFAULT;
            }
            fl->l_type = F_UNLCK;
            return 0;
        }
#endif
#ifdef F_SETLK
        case F_SETLK:
#endif
#ifdef F_SETLKW
        case F_SETLKW:
#endif
            return 0;
#ifdef F_GETOWN
        case F_GETOWN:
            return 0;
#endif
#ifdef F_SETOWN
        case F_SETOWN:
            return 0;
#endif
        default:
            return -ENOSYS;
        }
    }
    case SYS_readv:
    case SYS_writev: {
        int fd = (int)a0;
        const struct iovec *iov = (const struct iovec *)a1;
        int count = (int)a2;
        if (!iov || count < 0 || count > 1024) {
            return -EINVAL;
        }
        long total = 0;
        for (int i = 0; i < count; i++) {
            if ((long)iov[i].iov_len < 0) {
                return total > 0 ? total : -EINVAL;
            }
            if (iov[i].iov_len == 0) {
                continue;
            }
            long rc = nr == SYS_readv
                          ? oa_read(fd, iov[i].iov_base,
                                    (unsigned long)iov[i].iov_len)
                          : oa_write(fd, iov[i].iov_base,
                                     (unsigned long)iov[i].iov_len);
            if (rc < 0) {
                return total > 0 ? total : rc;
            }
            total += rc;
            if ((unsigned long)rc < iov[i].iov_len) {
                break;
            }
        }
        return total;
    }
    case SYS_fsync:
    case SYS_fdatasync:
        return oa_fsync((int)a0);
    case SYS_ftruncate:
        return oa_ftruncate((int)a0, (unsigned long)a1);
    case SYS_truncate: {
        const char *path = (const char *)a0;
        if (!path) {
            return -EFAULT;
        }
        long fd = oa_open(path, O_WRONLY, 0);
        if (fd < 0) {
            return fd;
        }
        long rc = oa_ftruncate((int)fd, (unsigned long)a1);
        long crc = oa_close((int)fd);
        return rc < 0 ? rc : crc;
    }
    case SYS_renameat: {
        const char *oldpath = (const char *)a1;
        const char *newpath = (const char *)a3;
        if (!oldpath || !newpath) {
            return -EFAULT;
        }
        char oldabs[OA_MUSL_PATH_MAX];
        char newabs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a0, oldpath, oldabs, sizeof(oldabs));
        if (rc != 0) {
            return rc;
        }
        rc = musl_at_resolve((int)a2, newpath, newabs, sizeof(newabs));
        if (rc != 0) {
            return rc;
        }
        return oa_rename(oldabs, newabs);
    }
    case SYS_symlinkat: {
        const char *target = (const char *)a0;
        const char *linkpath = (const char *)a2;
        if (!target || !linkpath) {
            return -EFAULT;
        }
        char abs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a1, linkpath, abs, sizeof(abs));
        if (rc != 0) {
            return rc;
        }
        return oa_symlink(target, abs);
    }
    case SYS_linkat: {
        const char *oldpath = (const char *)a1;
        const char *newpath = (const char *)a3;
        if (!oldpath || !newpath) {
            return -EFAULT;
        }
        char oldabs[OA_MUSL_PATH_MAX];
        char newabs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a0, oldpath, oldabs, sizeof(oldabs));
        if (rc != 0) {
            return rc;
        }
        rc = musl_at_resolve((int)a2, newpath, newabs, sizeof(newabs));
        if (rc != 0) {
            return rc;
        }
        return oa_link(oldabs, newabs);
    }
    case SYS_readlinkat: {
        const char *path = (const char *)a1;
        char *buf = (char *)a2;
        if (!path || !buf) {
            return -EFAULT;
        }
        char abs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (rc != 0) {
            return rc;
        }
        return oa_readlink(abs, buf, (unsigned long)a3);
    }
    case SYS_pread64:
    case SYS_pwrite64: {
        int fd = (int)a0;
        void *buf = (void *)a1;
        long size = a2;
        long off = a3;
        if (!buf) {
            return -EFAULT;
        }
        if (size < 0 || off < 0) {
            return -EINVAL;
        }
        long saved = oa_lseek(fd, 0, SEEK_CUR);
        if (saved < 0) {
            return saved;
        }
        long pos = oa_lseek(fd, off, SEEK_SET);
        if (pos < 0) {
            return pos;
        }
        long rc = nr == SYS_pread64
                      ? oa_read(fd, buf, (unsigned long)size)
                      : oa_write(fd, buf, (unsigned long)size);
        (void)oa_lseek(fd, saved, SEEK_SET);
        return rc;
    }
    case SYS_ppoll: {
        struct pollfd *fds = (struct pollfd *)(unsigned long)a0;
        unsigned long nfds = (unsigned long)a1;
        const struct timespec *ts = (const struct timespec *)(unsigned long)a2;
        if (!fds && nfds > 0) {
            return -EFAULT;
        }
        if (nfds > 256) {
            return -EINVAL;
        }
        long timeout = -1;
        if (ts) {
            if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
                ts->tv_nsec >= 1000000000L) {
                return -EINVAL;
            }
            long long ms = (long long)ts->tv_sec * 1000LL +
                           (ts->tv_nsec + 999999L) / 1000000L;
            if (ms > 0x7fffffffLL) {
                ms = 0x7fffffffLL;
            }
            timeout = (long)ms;
        }
        oa_pollfd_t ofds[256];
        for (unsigned long i = 0; i < nfds; i++) {
            ofds[i].fd = fds[i].fd;
            ofds[i].events = (unsigned int)(unsigned short)fds[i].events;
            ofds[i].revents = 0;
        }
        long rc = oa_poll(ofds, nfds, timeout);
        if (rc < 0) {
            return rc;
        }
        for (unsigned long i = 0; i < nfds; i++) {
            fds[i].revents = (short)ofds[i].revents;
        }
        return rc;
    }
    case SYS_pselect6: {
        int nfds = (int)a0;
        fd_set *rfds = (fd_set *)(unsigned long)a1;
        fd_set *wfds = (fd_set *)(unsigned long)a2;
        fd_set *efds = (fd_set *)(unsigned long)a3;
        const struct timespec *ts = (const struct timespec *)(unsigned long)a4;
        if (nfds < 0 || nfds > FD_SETSIZE) {
            return -EINVAL;
        }
        long timeout = -1;
        if (ts) {
            if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
                ts->tv_nsec >= 1000000000L) {
                return -EINVAL;
            }
            long long ms = (long long)ts->tv_sec * 1000LL +
                           (ts->tv_nsec + 999999L) / 1000000LL;
            if (ms > 0x7fffffffLL) {
                ms = 0x7fffffffLL;
            }
            timeout = (long)ms;
        }
        oa_pollfd_t pfds[FD_SETSIZE];
        int map[FD_SETSIZE];
        unsigned long count = 0;
        for (int fd = 0; fd < nfds; fd++) {
            unsigned int events = 0;
            if (rfds && FD_ISSET(fd, rfds)) {
                events |= OA_POLLIN;
            }
            if (wfds && FD_ISSET(fd, wfds)) {
                events |= OA_POLLOUT;
            }
            if (efds && FD_ISSET(fd, efds)) {
                events |= OA_POLLPRI;
            }
            if (!events) {
                continue;
            }
            pfds[count].fd = fd;
            pfds[count].events = events;
            pfds[count].revents = 0;
            map[count] = fd;
            count++;
        }
        long rc = oa_poll(pfds, count, timeout);
        if (rc < 0) {
            return rc;
        }
        if (rfds) {
            FD_ZERO(rfds);
        }
        if (wfds) {
            FD_ZERO(wfds);
        }
        if (efds) {
            FD_ZERO(efds);
        }
        int bits = 0;
        for (unsigned long i = 0; i < count; i++) {
            unsigned int rev = pfds[i].revents;
            int fd = map[i];
            if ((rev & (OA_POLLIN | OA_POLLHUP | OA_POLLERR | OA_POLLNVAL)) &&
                rfds) {
                FD_SET(fd, rfds);
                bits++;
            }
            if ((rev & (OA_POLLOUT | OA_POLLERR | OA_POLLNVAL)) && wfds) {
                FD_SET(fd, wfds);
                bits++;
            }
            if ((rev & (OA_POLLPRI | OA_POLLERR | OA_POLLNVAL)) && efds) {
                FD_SET(fd, efds);
                bits++;
            }
        }
        return bits;
    }
    case SYS_epoll_create1:
        return oa_epoll_create1((int)a0);
    case SYS_epoll_ctl: {
        int epfd = (int)a0;
        int op = (int)a1;
        int fd = (int)a2;
        const struct epoll_event *ev =
            (const struct epoll_event *)(unsigned long)a3;
        if (!ev) {
            return oa_epoll_ctl(epfd, op, fd, 0);
        }
        oa_epoll_event_t oev;
        memset(&oev, 0, sizeof(oev));
        oev.events = ev->events;
        memcpy(&oev.data, &ev->data, sizeof(ev->data));
        return oa_epoll_ctl(epfd, op, fd, &oev);
    }
    case SYS_epoll_pwait: {
        int epfd = (int)a0;
        struct epoll_event *events =
            (struct epoll_event *)(unsigned long)a1;
        int maxevents = (int)a2;
        long timeout = (long)a3;
        if (!events || maxevents <= 0) {
            return -EINVAL;
        }
        if (maxevents > 8) {
            maxevents = 8;
        }
        oa_epoll_event_t out[8];
        long rc = oa_epoll_wait(epfd, out, maxevents, timeout);
        if (rc < 0) {
            return rc;
        }
        for (long i = 0; i < rc; i++) {
            memset(&events[i], 0, sizeof(events[i]));
            events[i].events = out[i].events;
            memcpy(&events[i].data, &out[i].data, sizeof(events[i].data));
        }
        return rc;
    }
    case SYS_faccessat: {
        const char *path = (const char *)(unsigned long)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((a3 & 0x100) == 0) { /* AT_SYMLINK_NOFOLLOW */
            /* fallthrough to lstat check below */
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        oa_stat_t st;
        long rc;
#ifdef AT_SYMLINK_NOFOLLOW
        if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            rc = oa_lstat(abs, &st);
        } else {
            rc = oa_stat(abs, &st);
        }
#endif
        return rc < 0 ? rc : 0;
    }
    case SYS_umask: {
        static unsigned long g_umask = 022;
        unsigned long old = g_umask;
        g_umask = (unsigned long)a0 & 0777UL;
        return (long)old;
    }
    case SYS_fchmod:
        return oa_fchmod((int)a0, (unsigned int)a1);
    case SYS_fchmodat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            return -ENOTSUP;
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        return oa_chmod(abs, (unsigned int)a2);
    }
    case SYS_fchmodat2: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((a3 & ~(unsigned long)AT_SYMLINK_NOFOLLOW) != 0) {
            return -EINVAL;
        }
        if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            return -ENOTSUP;
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        return oa_chmod(abs, (unsigned int)a2);
    }
    case SYS_fchown:
        return oa_fchown((int)a0, (int)(unsigned int)a1,
                         (int)(unsigned int)a2);
    case SYS_fchownat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc;
        if (path[0] == 0 && (int)a0 >= 0) {
            return oa_fchown((int)a0, (int)(unsigned int)a2,
                             (int)(unsigned int)a3);
        }
        arc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        if ((a4 & AT_SYMLINK_NOFOLLOW) != 0) {
            return oa_lchown(abs, (int)(unsigned int)a2,
                             (int)(unsigned int)a3);
        }
        return oa_chown(abs, (int)(unsigned int)a2,
                        (int)(unsigned int)a3);
    }
    case SYS_pipe2: {
        int fds[2] = {-1, -1};
        long rc = oa_pipe(fds);
        if (rc < 0) {
            return rc;
        }
        int *out = (int *)(unsigned long)a0;
        if (!out) {
            (void)oa_pipe_close(fds[0]);
            (void)oa_pipe_close(fds[1]);
            return -EFAULT;
        }
        out[0] = fds[0];
        out[1] = fds[1];
        musl_fd_meta_set(fds[0], (int)a1 & O_NONBLOCK,
                         ((int)a1 & O_CLOEXEC) != 0, 0);
        musl_fd_meta_set(fds[1], 1 | ((int)a1 & O_NONBLOCK),
                         ((int)a1 & O_CLOEXEC) != 0, 0);
        return 0;
    }
    case SYS_ioctl: {
        int fd = (int)a0;
        if (a1 == TIOCGWINSZ && fd >= 0 && fd <= 2) {
            if (a2) {
                memset((void *)(unsigned long)a2, 0, 8);
            }
            return 0;
        }
        return -ENOTTY;
    }
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
