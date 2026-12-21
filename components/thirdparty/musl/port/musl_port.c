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
#include <sys/mman.h>
#include <sys/stat.h>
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

static int g_errno;
int *__oa_musl_errno_slot(void);

int *__errno_location(void) {
    int *slot = __oa_musl_errno_slot();
    return slot ? slot : &g_errno;
}

int *___errno_location(void) {
    return __errno_location();
}

void __lock(volatile int *lock) {
    if (!lock) {
        return;
    }
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) != 0) {
        while (__atomic_load_n(lock, __ATOMIC_RELAXED) != 0) {
        }
    }
}

void __unlock(volatile int *lock) {
    if (lock) {
        __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
    }
}

int wctomb(char *s, wchar_t wc) {
    if (!s) {
        return 0;
    }
    unsigned long c = (unsigned long)wc;
    if (c < 0x80UL) {
        s[0] = (char)c;
        return 1;
    }
    if (c < 0x800UL) {
        s[0] = (char)(0xC0UL | (c >> 6));
        s[1] = (char)(0x80UL | (c & 0x3FUL));
        return 2;
    }
    if (c < 0x10000UL) {
        s[0] = (char)(0xE0UL | (c >> 12));
        s[1] = (char)(0x80UL | ((c >> 6) & 0x3FUL));
        s[2] = (char)(0x80UL | (c & 0x3FUL));
        return 3;
    }
    if (c < 0x110000UL) {
        s[0] = (char)(0xF0UL | (c >> 18));
        s[1] = (char)(0x80UL | ((c >> 12) & 0x3FUL));
        s[2] = (char)(0x80UL | ((c >> 6) & 0x3FUL));
        s[3] = (char)(0x80UL | (c & 0x3FUL));
        return 4;
    }
    errno = EILSEQ;
    return -1;
}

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
    st->st_mode = oa->type == 2
                      ? (S_IFDIR | 0755)
                      : (oa->type == 3 ? (S_IFLNK | 0777)
                                       : (S_IFREG | 0644));
    st->st_nlink = 1;
    st->st_size = (off_t)oa->size;
    st->st_blksize = 4096;
    return 0;
}

long __oa_musl_syscall(long nr, long a0, long a1, long a2, long a3,
                       long a4, long a5) {
    switch (nr) {
    case SYS_read:
        return oa_read((int)a0, (void *)a1, (unsigned long)a2);
    case SYS_write:
        return oa_write((int)a0, (const void *)a1, (unsigned long)a2);
#ifdef SYS_open
    case SYS_open:
        return oa_open((const char *)a0, (int)a1, (int)a2);
#endif
    case SYS_openat:
        return oa_open((const char *)a1, (int)a2, (int)a3);
    case SYS_close:
        return oa_close((int)a0);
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
        stx.mode = (unsigned short)(st.type == 2
                                        ? (S_IFDIR | 0755)
                                        : (st.type == 3
                                               ? (S_IFLNK | 0777)
                                               : (S_IFREG | 0644)));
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
    case SYS_dup:
        return oa_dup((int)a0);
    case SYS_dup3: {
        int oldfd = (int)a0;
        int newfd = (int)a1;
        if (oldfd == newfd) {
            return -EINVAL;
        }
        return oa_dup2(oldfd, newfd);
    }
    case SYS_fcntl: {
        int fd = (int)a0;
        int cmd = (int)a1;
        switch (cmd) {
        case F_GETFD:
        case F_SETFD:
        case F_GETFL:
        case F_SETFL:
            return 0;
        case F_DUPFD:
#ifdef F_DUPFD_CLOEXEC
        case F_DUPFD_CLOEXEC:
#endif
            return oa_dup(fd);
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
        return 0;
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
    case SYS_ioctl:
        return -ENOTTY;
    case SYS_getpid: {
        long value = oa_getpid();
        return value >= 0 ? value : 1;
    }
    case SYS_gettid: {
        long value = oa_gettid();
        return value >= 0 ? value : 1;
    }
    case SYS_getuid:
    case SYS_geteuid:
    case SYS_getgid:
    case SYS_getegid:
        return 0;
    case SYS_exit:
        (void)oa_exit((int)a0);
        return 0;
    case SYS_exit_group:
        (void)oa_exit_group((int)a0);
        return 0;
    case SYS_brk:
        return musl_brk(a0);
    default:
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

void *__mmap(void *start, size_t len, int prot, int flags, int fd,
             off_t off) {
    if (!start && fd < 0 && off == 0) {
        if (len == 0) {
            errno = EINVAL;
            return MAP_FAILED;
        }
        if (len < (size_t)(SIZE_MAX - 4095UL)) {
            unsigned long size = ((unsigned long)len + 4095UL) & ~4095UL;
            long va = oa_mmap(size);
            if (va > 0) {
                return (void *)va;
            }
        }
    }
    (void)prot;
    (void)flags;
    return musl_arena_mmap(start, len);
}

int __munmap(void *start, size_t len) {
    if (!start || !len) {
        return 0;
    }
    (void)oa_munmap(start, (unsigned long)len);
    return 0;
}

void *__mremap(void *old_address, size_t old_size, size_t new_size,
               int flags, ...) {
    (void)old_address;
    (void)old_size;
    (void)new_size;
    (void)flags;
    return MAP_FAILED;
}

int __mprotect(void *addr, size_t len, int prot) {
    long rc = oa_mprotect(addr, (unsigned long)len, prot);
    if (rc == -ENOSYS || rc == -ENOTSUP) {
        return 0;
    }
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int __madvise(void *addr, size_t len, int advice) {
    (void)addr;
    (void)len;
    (void)advice;
    return 0;
}

void __vm_wait(void) {
}

void __vm_lock(void) {
}

void __vm_unlock(void) {
}
