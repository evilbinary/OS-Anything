/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * musl 1.2.5 libuser adaptation layer.
 *
 * All OS-Anything specific behaviour lives here and in syscall_arch.h:
 *  - Linux syscall numbers are translated to libuser oa_* calls, so the
 *    same musl objects link against the IPC, syscall and direct backends.
 *  - errno uses a per-thread slot once pthread TLS is initialized, with a
 *    process-global fallback for single-threaded backends.
 *  - A small static heap backs brk/mmap for the oldmalloc allocator until
 *    libuser grows a full memory-management API.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>
#include <wchar.h>

#include "libc.h"
#include "libuser.h"

/* musl internal global used by oldmalloc and a few other objects. */
struct __libc __libc = {
    .page_size = 4096,
    .need_locks = 0,
};

char *strerror(int e) {
    switch (e) {
#define E(n, s) case n: return (char *)s;
#include "__strerror.h"
#undef E
    default:
        return (char *)"No error information";
    }
}

int strerror_r(int e, char *buf, size_t len) {
    const char *msg = strerror(e);
    size_t need = strlen(msg) + 1;
    if (!buf || len == 0) {
        return ERANGE;
    }
    if (need > len) {
        size_t n = len - 1;
        memcpy(buf, msg, n);
        buf[n] = 0;
        return ERANGE;
    }
    memcpy(buf, msg, need);
    return 0;
}

/* musl internal __strerror.h table lives in src/errno. */
/* Keep a small static heap for the freestanding allocator backend.  Large
 * runtimes (for example the Rust NSH desktop daemon) may provide a strong
 * oa_musl_heap_region() symbol backed by their own larger BSS arena. */
#define OA_MUSL_HEAP_SIZE (64U * 1024U)
static unsigned char g_musl_heap[OA_MUSL_HEAP_SIZE] __attribute__((aligned(4096)));
static unsigned long g_musl_brk;
static unsigned long g_musl_mmap_next;

__attribute__((__weak__))
unsigned char *oa_musl_heap_region(unsigned long *size) {
    if (size) {
        *size = OA_MUSL_HEAP_SIZE;
    }
    return g_musl_heap;
}

static unsigned long g_heap_base;
static unsigned long g_heap_size;

static void heap_probe(void) {
    if (g_heap_base != 0) {
        return;
    }
    unsigned long size = 0;
    unsigned char *base = oa_musl_heap_region(&size);
    if (!base || size == 0) {
        base = g_musl_heap;
        size = OA_MUSL_HEAP_SIZE;
    }
    g_heap_base = (unsigned long)base;
    g_heap_size = size;
}

static unsigned long heap_start(void) {
    heap_probe();
    return g_heap_base;
}

static unsigned long heap_end(void) {
    heap_probe();
    return g_heap_base + g_heap_size;
}

/* Build-time UTC base for CLOCK_REALTIME: EL0 images have no RTC, so pair
 * the monotonic libuser tick source with the compilation timestamp, matching
 * the NSH runtime's historical clock semantics. */
static long long musl_days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy =
        (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097 + (long long)doe - 719468;
}

static long long musl_realtime_base_sec(void) {
    static long long cached = -1;
    if (cached >= 0) {
        return cached;
    }
    const char *mon = __DATE__;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = 1;
    for (int i = 0; i < 12; i++) {
        if (mon[0] == months[i * 3] && mon[1] == months[i * 3 + 1] &&
            mon[2] == months[i * 3 + 2]) {
            month = i + 1;
            break;
        }
    }
    int day = (mon[4] == ' ' ? 0 : mon[4] - '0') * 10 + (mon[5] - '0');
    int year = (mon[7] - '0') * 1000 + (mon[8] - '0') * 100 +
               (mon[9] - '0') * 10 + (mon[10] - '0');
    const char *tm = __TIME__;
    int hour = (tm[0] - '0') * 10 + (tm[1] - '0');
    int minute = (tm[3] - '0') * 10 + (tm[4] - '0');
    int second = (tm[6] - '0') * 10 + (tm[7] - '0');
    cached = musl_days_from_civil(year, (unsigned)month, (unsigned)day) *
                 86400LL +
             hour * 3600LL + minute * 60LL + second;
    return cached;
}

static int musl_is_realtime_clock(int clk) {
#ifdef CLOCK_REALTIME
    if (clk == CLOCK_REALTIME) {
        return 1;
    }
#endif
#ifdef CLOCK_REALTIME_COARSE
    if (clk == CLOCK_REALTIME_COARSE) {
        return 1;
    }
#endif
    return 0;
}

static long long musl_clock_ms_for(int clk) {
    long ms = oa_clock_ms();
    if (ms < 0) {
        return (long long)ms;
    }
    long long total = (long long)ms;
    if (musl_is_realtime_clock(clk)) {
        total += musl_realtime_base_sec() * 1000LL;
    }
    return total;
}

static long musl_brk(long addr) {
    long rc = oa_brk((unsigned long)addr);
    if (rc >= 0) {
        return rc;
    }
    if (!g_musl_brk) {
        g_musl_brk = heap_start();
    }
    if (addr == 0) {
        return (long)g_musl_brk;
    }
    unsigned long limit = g_musl_mmap_next ? g_musl_mmap_next : heap_end();
    if (addr < (long)heap_start() || addr > (long)limit) {
        return -ENOMEM;
    }
    g_musl_brk = (unsigned long)addr;
    return addr;
}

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
typedef struct {
    unsigned char used;
    unsigned char cloexec;
    unsigned long flags;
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

static void musl_fd_meta_set(int fd, int flags, int cloexec) {
    musl_fd_meta_init();
    if (fd < 0 || fd >= OA_MUSL_MAX_FD) {
        return;
    }
    g_musl_fd_meta[fd].used = 1;
    g_musl_fd_meta[fd].flags = musl_status_flags(flags);
    g_musl_fd_meta[fd].cloexec = cloexec ? 1 : 0;
}

static void musl_fd_meta_copy(int oldfd, int newfd, int cloexec) {
    musl_fd_meta_init();
    if (newfd < 0 || newfd >= OA_MUSL_MAX_FD) {
        return;
    }
    if (oldfd >= 0 && oldfd < OA_MUSL_MAX_FD && g_musl_fd_meta[oldfd].used) {
        g_musl_fd_meta[newfd] = g_musl_fd_meta[oldfd];
    } else {
        g_musl_fd_meta[newfd].used = 1;
        g_musl_fd_meta[newfd].flags = 0;
        g_musl_fd_meta[newfd].cloexec = 0;
    }
    g_musl_fd_meta[newfd].cloexec = cloexec ? 1 : 0;
}

static void musl_fd_meta_clear(int fd) {
    musl_fd_meta_init();
    if (fd >= 0 && fd < OA_MUSL_MAX_FD) {
        g_musl_fd_meta[fd].used = 0;
        g_musl_fd_meta[fd].cloexec = 0;
        g_musl_fd_meta[fd].flags = 0;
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

static void *musl_arena_mmap(void *start, size_t len);

void __oa_musl_syscall_stub(const char *name, long nr, long a0, long a1,
                           long a2, long a3, long a4, long a5);
void __oa_musl_clear_child_tid(void);
static long musl_do_mremap(void *old_address, unsigned long old_size,
                           unsigned long new_size, int flags);

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

long __oa_musl_syscall(long nr, long a0, long a1, long a2, long a3,
                       long a4, long a5) {
    switch (nr) {
    case SYS_read:
        return oa_read((int)a0, (void *)a1, (unsigned long)a2);
    case SYS_write:
        return oa_write((int)a0, (const void *)a1, (unsigned long)a2);
#ifdef SYS_open
    case SYS_open: {
        long rc = oa_open((const char *)a0, (int)a1, (int)a2);
        if (rc >= 0) {
            musl_fd_meta_set((int)rc, (int)a1,
                             (a1 & O_CLOEXEC) != 0);
        }
        return rc;
    }
#endif
    case SYS_openat: {
        long rc = oa_open((const char *)a1, (int)a2, (int)a3);
        if (rc >= 0) {
            musl_fd_meta_set((int)rc, (int)a2,
                             (a2 & O_CLOEXEC) != 0);
        }
        return rc;
    }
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
#ifdef SYS_newfstatat
    case SYS_newfstatat: {
        oa_stat_t st;
        const char *path = (const char *)a1;
        long rc;
        if (!path) {
            return -EFAULT;
        }
        if ((int)a0 >= 0 && path[0] == 0) {
            rc = oa_fstat((int)a0, &st);
        } else if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            rc = oa_lstat(path, &st);
        } else {
            rc = oa_stat(path, &st);
        }
        if (rc < 0) {
            return rc;
        }
        return stat_from_oa((struct stat *)a2, &st);
    }
#endif
#ifdef SYS_statx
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
        if (dirfd >= 0 && path && path[0] == 0) {
            rc = oa_fstat(dirfd, &st);
        } else if (path && (flags & AT_SYMLINK_NOFOLLOW) != 0) {
            rc = oa_lstat(path, &st);
        } else {
            rc = oa_stat(path, &st);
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
#endif
#ifdef SYS_stat
    case SYS_stat: {
        oa_stat_t st;
        long rc = oa_stat((const char *)a0, &st);
        if (rc < 0) {
            return rc;
        }
        return stat_from_oa((struct stat *)a1, &st);
    }
#endif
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
    case SYS_mkdirat:
        return oa_mkdir((const char *)a1);
    case SYS_unlinkat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
#ifdef AT_REMOVEDIR
        if ((a2 & AT_REMOVEDIR) != 0) {
            return oa_rmdir(path);
        }
#endif
        return oa_unlink(path);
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
#ifdef SYS_fdatasync
    case SYS_fdatasync:
#endif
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
        return oa_rename(oldpath, newpath);
    }
#ifdef SYS_symlinkat
    case SYS_symlinkat: {
        const char *target = (const char *)a0;
        const char *linkpath = (const char *)a2;
        if (!target || !linkpath) {
            return -EFAULT;
        }
        return oa_symlink(target, linkpath);
    }
#endif
#ifdef SYS_symlink
    case SYS_symlink:
        return oa_symlink((const char *)a0, (const char *)a1);
#endif
#ifdef SYS_linkat
    case SYS_linkat: {
        const char *oldpath = (const char *)a1;
        const char *newpath = (const char *)a3;
        if (!oldpath || !newpath) {
            return -EFAULT;
        }
        return oa_link(oldpath, newpath);
    }
#endif
#ifdef SYS_link
    case SYS_link:
        return oa_link((const char *)a0, (const char *)a1);
#endif
#ifdef SYS_readlinkat
    case SYS_readlinkat: {
        const char *path = (const char *)a1;
        char *buf = (char *)a2;
        if (!path || !buf) {
            return -EFAULT;
        }
        return oa_readlink(path, buf, (unsigned long)a3);
    }
#endif
#ifdef SYS_readlink
    case SYS_readlink: {
        const char *path = (const char *)a0;
        char *buf = (char *)a1;
        if (!path || !buf) {
            return -EFAULT;
        }
        return oa_readlink(path, buf, (unsigned long)a2);
    }
#endif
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
    case SYS_clock_gettime: {
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (!ts) {
            return -EFAULT;
        }
        long long ms = musl_clock_ms_for((int)a0);
        if (ms < 0) {
            return ms;
        }
        ts->tv_sec = (long)(ms / 1000LL);
        ts->tv_nsec = (long)(ms % 1000LL) * 1000000L;
        return 0;
    }
    case SYS_clock_getres: {
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (ts) {
            ts->tv_sec = 0;
            ts->tv_nsec = 1000000L;
        }
        return 0;
    }
    case SYS_nanosleep: {
        const struct timespec *req =
            (const struct timespec *)(unsigned long)a0;
        struct timespec *rem = (struct timespec *)(unsigned long)a1;
        if (!req) {
            return -EFAULT;
        }
        if (req->tv_sec < 0 || req->tv_nsec < 0 ||
            req->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long ms = (long long)req->tv_sec * 1000LL +
                       (req->tv_nsec + 999999L) / 1000000L;
        if (rem) {
            rem->tv_sec = 0;
            rem->tv_nsec = 0;
        }
        if (ms > 0) {
            long rc = oa_sleep_ms((unsigned long)ms);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
        }
        return 0;
    }
    case SYS_clock_nanosleep: {
        int flags = (int)a1;
        const struct timespec *req =
            (const struct timespec *)(unsigned long)a2;
        struct timespec *rem = (struct timespec *)(unsigned long)a3;
        if (!req) {
            return -EFAULT;
        }
        if (req->tv_sec < 0 || req->tv_nsec < 0 ||
            req->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long target = (long long)req->tv_sec * 1000LL +
                           (req->tv_nsec + 999999L) / 1000000L;
        long long ms = target;
        if (flags & 1) {
            long long now = musl_clock_ms_for((int)a0);
            if (now < 0) {
                return now;
            }
            ms = target - now;
        }
        if (rem) {
            rem->tv_sec = 0;
            rem->tv_nsec = 0;
        }
        if (ms > 0) {
            long rc = oa_sleep_ms((unsigned long)ms);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
        }
        return 0;
    }
    case SYS_gettimeofday: {
        struct timeval *tv = (struct timeval *)(unsigned long)a0;
        if (tv) {
            long long ms = musl_clock_ms_for(0);
            if (ms < 0) {
                return ms;
            }
            tv->tv_sec = (long)(ms / 1000LL);
            tv->tv_usec = (long)(ms % 1000LL) * 1000L;
        }
        return 0;
    }
#ifdef SYS_sched_yield
    case SYS_sched_yield:
        return 0;
#endif
#ifdef SYS_rt_sigaction
    case SYS_rt_sigaction: {
        struct {
            void (*handler)(int);
            unsigned long flags;
            void (*restorer)(void);
            unsigned int mask[2];
        } *ksa = (void *)(unsigned long)a1;
        struct {
            void (*handler)(int);
            unsigned long flags;
            void (*restorer)(void);
            unsigned int mask[2];
        } *kso = (void *)(unsigned long)a2;
        oa_sigaction_t act;
        oa_sigaction_t prev;
        if (ksa) {
            memset(&act, 0, sizeof(act));
            act.flags = (int)(ksa->flags &
                              (OA_SA_SIGINFO | OA_SA_NODEFER |
                               OA_SA_RESETHAND | OA_SA_RESTART));
            act.mask = (unsigned long)ksa->mask[0] |
                       ((unsigned long)ksa->mask[1] << 32);
            if (ksa->flags & OA_SA_SIGINFO) {
                act.sigaction_fn =
                    (void (*)(int, oa_siginfo_t *, void *))ksa->handler;
            } else {
                act.handler = ksa->handler;
            }
        }
        long rc = oa_sigaction((int)a0, ksa ? &act : 0,
                               kso ? &prev : 0);
        if (rc < 0) {
            return rc;
        }
        if (kso) {
            memset(kso, 0, sizeof(*kso));
            if (prev.flags & OA_SA_SIGINFO) {
                kso->handler =
                    (void (*)(int))prev.sigaction_fn;
            } else {
                kso->handler = prev.handler;
            }
            kso->flags = (unsigned long)prev.flags;
            kso->mask[0] = (unsigned int)prev.mask;
            kso->mask[1] = (unsigned int)(prev.mask >> 32);
        }
        return 0;
    }
#endif
#ifdef SYS_rt_sigprocmask
    case SYS_rt_sigprocmask: {
        unsigned long mask = 0;
        unsigned long oldmask = 0;
        if (a1) {
            memcpy(&mask, (const void *)(unsigned long)a1, sizeof(mask));
        }
        long rc = oa_sigprocmask_mask((int)a0, mask,
                                      a2 ? &oldmask : 0);
        if (rc < 0) {
            return rc;
        }
        if (a2) {
            memcpy((void *)(unsigned long)a2, &oldmask, sizeof(oldmask));
        }
        return 0;
    }
#endif
#ifdef SYS_rt_sigpending
    case SYS_rt_sigpending: {
        unsigned long pending = 0;
        long rc = oa_sigpending_mask(&pending);
        if (rc < 0) {
            return rc;
        }
        if (a0) {
            memcpy((void *)(unsigned long)a0, &pending, sizeof(pending));
        }
        return 0;
    }
#endif
#ifdef SYS_rt_sigsuspend
    case SYS_rt_sigsuspend: {
        unsigned long mask = 0;
        if (a0) {
            memcpy(&mask, (const void *)(unsigned long)a0, sizeof(mask));
        }
        return oa_sigsuspend_mask(mask);
    }
#endif
#ifdef SYS_tkill
    case SYS_tkill:
        return oa_raise((int)a1);
#endif
#ifdef SYS_tgkill
    case SYS_tgkill:
        if (a0 == a1) {
            return oa_raise((int)a2);
        }
        return oa_kill((long)a0, (long)a2);
#endif
    case SYS_kill:
        return oa_kill((long)a0, (long)a1);
#ifdef SYS_rt_sigqueueinfo
    case SYS_rt_sigqueueinfo:
        return oa_kill((long)a0, (long)a1);
#endif
#ifdef SYS_sigaltstack
    case SYS_sigaltstack: {
        const oa_stack_t *ss =
            (const oa_stack_t *)(unsigned long)a0;
        oa_stack_t *old = (oa_stack_t *)(unsigned long)a1;
        return oa_sigaltstack(ss, old);
    }
#endif
#ifdef SYS_ppoll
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
#endif
#ifdef SYS_pselect6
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
#endif
#ifdef SYS_epoll_create1
    case SYS_epoll_create1:
        return oa_epoll_create1((int)a0);
#endif
#ifdef SYS_epoll_ctl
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
#endif
#ifdef SYS_epoll_pwait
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
#endif
#ifdef SYS_futex
    case SYS_futex: {
        void *uaddr = (void *)(unsigned long)a0;
        int op = (int)a1;
        int base = op & 0x7f;
        int val = (int)a2;
        const struct timespec *ts =
            (const struct timespec *)(unsigned long)a3;
        (void)a4;
        (void)a5;
        if (base == 0 || base == 9) {
            if (base == 9 && a5 == 0) {
                return -EINVAL;
            }
            long timeout_ms = 0;
            int has_timeout = ts != 0;
            if (ts) {
                if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
                    ts->tv_nsec >= 1000000000L) {
                    return -EINVAL;
                }
                long long raw_ms =
                    (long long)ts->tv_sec * 1000LL +
                    (ts->tv_nsec + 999999L) / 1000000L;
                long long wait_ms = raw_ms;
                if (base == 9) {
                    int clk = (op & 0x100) ? 0 : 1;
                    long long now = musl_clock_ms_for(clk);
                    if (now < 0) {
                        return now;
                    }
                    wait_ms -= now;
                    if (wait_ms <= 0) {
                        return -ETIMEDOUT;
                    }
                }
                timeout_ms = wait_ms > 0x7fffffffLL
                                 ? 0x7fffffffL
                                 : (long)wait_ms;
                if (timeout_ms == 0) {
                    timeout_ms = 1;
                }
            }
            long rc = has_timeout
                          ? oa_futex_wait_timeout(uaddr,
                                                  (unsigned int)val,
                                                  (unsigned long)timeout_ms)
                          : oa_futex_wait(uaddr, (unsigned int)val);
            if (rc == 0 && has_timeout) {
                unsigned int word = __atomic_load_n(
                    (unsigned int *)uaddr, __ATOMIC_ACQUIRE);
                if (word == (unsigned int)val) {
                    return -ETIMEDOUT;
                }
            }
            return rc;
        }
        if (base == 1 || base == 10) {
            if (base == 10 && a5 == 0) {
                return -EINVAL;
            }
            return oa_futex_wake(uaddr, val);
        }
        if (base == 3 || base == 4) {
            (void)oa_futex_wake(uaddr, 0x7fffffff);
            void *uaddr2 = (void *)(unsigned long)a4;
            if (uaddr2) {
                (void)oa_futex_wake(uaddr2, 0x7fffffff);
            }
            return 0;
        }
        return -ENOSYS;
    }
#endif
#ifdef SYS_set_tid_address
    case SYS_set_tid_address:
        return oa_gettid();
#endif
#ifdef SYS_set_robust_list
    case SYS_set_robust_list:
        return 0;
#endif
#ifdef SYS_get_robust_list
    case SYS_get_robust_list:
        return -ENOSYS;
#endif
#ifdef SYS_membarrier
    case SYS_membarrier:
        return 0;
#endif
#ifdef SYS_rseq
    case SYS_rseq:
        return -ENOSYS;
#endif
#ifdef SYS_sched_setscheduler
    case SYS_sched_setscheduler:
        return 0;
#endif
    case SYS_mmap: {
        long rc = oa_mmap_ex((void *)(unsigned long)a0,
                             (unsigned long)a1, (int)a2, (int)a3,
                             (int)a4, (long)a5);
        if (rc <= 0 && a0 == 0 && (int)a4 < 0 && a5 == 0 &&
            ((int)a3 & MAP_FIXED) == 0) {
            void *fb = musl_arena_mmap(0, (size_t)a1);
            if (fb != MAP_FAILED) {
                return (long)fb;
            }
            return -ENOMEM;
        }
        return rc;
    }
    case SYS_munmap:
        return oa_munmap_ex((void *)(unsigned long)a0,
                            (unsigned long)a1);
    case SYS_mprotect:
        return oa_mprotect_ex((void *)(unsigned long)a0,
                              (unsigned long)a1, (int)a2);
    case SYS_msync:
        return oa_msync_ex((void *)(unsigned long)a0,
                           (unsigned long)a1, (int)a2);
#ifdef SYS_mremap
    case SYS_mremap:
        return musl_do_mremap((void *)(unsigned long)a0,
                              (unsigned long)a1, (unsigned long)a2,
                              (int)a3);
#endif
#ifdef SYS_madvise
    case SYS_madvise:
        if (!a0 || a1 == 0) {
            return -EINVAL;
        }
        return 0;
#endif
    case SYS_faccessat: {
        const char *path = (const char *)(unsigned long)a1;
        if (!path) {
            return -EFAULT;
        }
        oa_stat_t st;
        long rc = oa_stat(path, &st);
        return rc < 0 ? rc : 0;
    }
    case SYS_uname: {
        struct utsname *u = (struct utsname *)(unsigned long)a0;
        if (!u) {
            return -EFAULT;
        }
        memset(u, 0, sizeof(*u));
        const char *vals[5] = {"OS-Anything", "oa", "0.1", "0.1", "aarch64"};
        size_t caps[5] = {
            sizeof(u->sysname), sizeof(u->nodename), sizeof(u->release),
            sizeof(u->version), sizeof(u->machine)
        };
        char *dsts[5] = {u->sysname, u->nodename, u->release, u->version,
                         u->machine};
        for (int i = 0; i < 5; i++) {
            size_t n = strlen(vals[i]);
            if (n >= caps[i]) {
                n = caps[i] - 1;
            }
            memcpy(dsts[i], vals[i], n);
            dsts[i][n] = 0;
        }
        return 0;
    }
    case SYS_umask: {
        static unsigned long g_umask = 022;
        unsigned long old = g_umask;
        g_umask = (unsigned long)a0 & 0777UL;
        return (long)old;
    }
#ifdef SYS_fchmod
    case SYS_fchmod:
        return oa_fchmod((int)a0, (unsigned int)a1);
#endif
#ifdef SYS_fchmodat
    case SYS_fchmodat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((int)a0 != AT_FDCWD && path[0] != '/') {
            return -ENOTSUP;
        }
        if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            return -ENOTSUP;
        }
        return oa_chmod(path, (unsigned int)a2);
    }
#endif
#ifdef SYS_fchmodat2
    case SYS_fchmodat2: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((int)a0 != AT_FDCWD && path[0] != '/') {
            return -ENOTSUP;
        }
        if ((a3 & ~(unsigned long)AT_SYMLINK_NOFOLLOW) != 0) {
            return -EINVAL;
        }
        if ((a3 & AT_SYMLINK_NOFOLLOW) != 0) {
            return -ENOTSUP;
        }
        return oa_chmod(path, (unsigned int)a2);
    }
#endif
#ifdef SYS_fchown
    case SYS_fchown:
        return oa_fchown((int)a0, (int)(unsigned int)a1,
                         (int)(unsigned int)a2);
#endif
#ifdef SYS_fchownat
    case SYS_fchownat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        if ((int)a0 != AT_FDCWD && path[0] != '/') {
            return -ENOTSUP;
        }
        if ((a4 & AT_SYMLINK_NOFOLLOW) != 0) {
            return oa_lchown(path, (int)(unsigned int)a2,
                             (int)(unsigned int)a3);
        }
        return oa_chown(path, (int)(unsigned int)a2,
                        (int)(unsigned int)a3);
    }
#endif
#ifdef SYS_chown
    case SYS_chown:
        return oa_chown((const char *)a0, (int)(unsigned int)a1,
                        (int)(unsigned int)a2);
#endif
#ifdef SYS_lchown
    case SYS_lchown:
        return oa_lchown((const char *)a0, (int)(unsigned int)a1,
                         (int)(unsigned int)a2);
#endif
#ifdef SYS_pipe2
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
                         ((int)a1 & O_CLOEXEC) != 0);
        musl_fd_meta_set(fds[1], 1 | ((int)a1 & O_NONBLOCK),
                         ((int)a1 & O_CLOEXEC) != 0);
        return 0;
    }
#endif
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
    case SYS_getppid: {
        long value = oa_getppid();
        return value >= 0 ? value : 0;
    }
#ifdef SYS_clone
    case SYS_clone:
        if (a1 == 0) {
            return oa_fork();
        }
        return -ENOSYS;
#endif
    case SYS_wait4: {
        int options = (int)a2;
        return oa_waitpid((long)a0, (int *)(unsigned long)a1,
                          (options & 1) != 0);
    }
    case SYS_execve:
        return oa_execve((const char *)(unsigned long)a0,
                         (char *const *)(unsigned long)a1,
                         (char *const *)(unsigned long)a2);
    case SYS_getpid: {
        long value = oa_getpid();
        return value >= 0 ? value : 1;
    }
    case SYS_gettid: {
        long value = oa_gettid();
        return value >= 0 ? value : 1;
    }
    case SYS_getuid:
        return oa_getuid();
    case SYS_geteuid:
        return oa_geteuid();
    case SYS_getgid:
        return oa_getgid();
    case SYS_getegid:
        return oa_getegid();
    case SYS_exit:
        __oa_musl_clear_child_tid();
        (void)oa_exit((int)a0);
        return 0;
    case SYS_exit_group:
        (void)oa_exit_group((int)a0);
        return 0;
    case SYS_brk:
        return musl_brk(a0);
    default:
        __oa_musl_syscall_stub("unimplemented", nr, a0, a1, a2, a3, a4, a5);
        return -ENOSYS;
    }
}

long __syscall_cp(long n, long a0, long a1, long a2, long a3,
                  long a4, long a5) {
    return __oa_musl_syscall(n, a0, a1, a2, a3, a4, a5);
}

long __syscall_ret(unsigned long r) {
    if (r > -4096UL) {
        errno = (int)-r;
        return -1;
    }
    return (long)r;
}

long syscall(long n, ...) {
    va_list ap;
    va_start(ap, n);
    long a0 = va_arg(ap, long);
    long a1 = va_arg(ap, long);
    long a2 = va_arg(ap, long);
    long a3 = va_arg(ap, long);
    long a4 = va_arg(ap, long);
    long a5 = va_arg(ap, long);
    va_end(ap);
    return __syscall_ret((unsigned long)__oa_musl_syscall(
        n, a0, a1, a2, a3, a4, a5));
}

/* oldmalloc mmap fallbacks: try the backend's mmap syscall first so a real
 * address-space implementation (monolithic aspace mmap region) can back large
 * allocations; otherwise keep the static arena for single-address-space
 * backends.  brk grows upward from the bottom of the arena while large
 * allocations come downward from the top, so the two never overlap. */
static void *musl_arena_mmap(void *start, size_t len) {
    if (start) {
        return start;
    }
    if (len == 0) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    unsigned long size = ((unsigned long)len + 4095UL) & ~4095UL;
    if (size < len || size > heap_end() - heap_start()) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    unsigned long top = g_musl_mmap_next ? g_musl_mmap_next : heap_end();
    top &= ~4095UL;
    unsigned long floor = g_musl_brk ? g_musl_brk : heap_start();
    if (top < size || top - size < floor) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    top -= size;
    g_musl_mmap_next = top;
    return (void *)top;
}

static long musl_do_mremap(void *old_address, unsigned long old_size,
                           unsigned long new_size, int flags) {
    if (!old_address || old_size == 0 || new_size == 0) {
        return -EINVAL;
    }
    if (flags & ~MREMAP_MAYMOVE) {
        return -EINVAL;
    }
    unsigned long old_aligned = (old_size + 4095UL) & ~4095UL;
    if (old_aligned < old_size) {
        return -ENOMEM;
    }
    if (new_size <= old_size) {
        unsigned long keep = (new_size + 4095UL) & ~4095UL;
        if (keep < old_aligned) {
            (void)oa_munmap_ex((char *)old_address + keep,
                               old_aligned - keep);
        }
        return (long)old_address;
    }
    if (!(flags & MREMAP_MAYMOVE)) {
        return -ENOMEM;
    }
    unsigned long alloc = (new_size + 4095UL) & ~4095UL;
    if (alloc < new_size) {
        return -ENOMEM;
    }
    long rc = oa_mmap_ex(0, alloc, OA_PROT_READ | OA_PROT_WRITE,
                         0, -1, 0);
    if (rc <= 0) {
        void *fb = musl_arena_mmap(0, alloc);
        if (fb != MAP_FAILED) {
            rc = (long)fb;
        } else {
            return rc < 0 ? rc : -ENOMEM;
        }
    }
    memcpy((void *)rc, old_address, old_size);
    (void)oa_munmap_ex(old_address, old_aligned);
    return rc;
}

void *__mremap(void *old_address, size_t old_size, size_t new_size,
               int flags, ...) {
    long rc = musl_do_mremap(old_address, (unsigned long)old_size,
                             (unsigned long)new_size, flags);
    if (rc < 0) {
        errno = (int)-rc;
        return MAP_FAILED;
    }
    return (void *)rc;
}

int __madvise(void *addr, size_t len, int advice) {
    (void)advice;
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

void __vm_wait(void) {
}

void __vm_lock(void) {
}

void __vm_unlock(void) {
}
