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
#include <time.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

static unsigned int g_musl_pkey_next = 1;
static unsigned int g_musl_umask = 022;
static int g_musl_mlock_flags;

int __oa_musl_mlock_future(void) {
    return (g_musl_mlock_flags & MCL_FUTURE) != 0;
}

int __oa_musl_mlock_active(void) {
    return g_musl_mlock_flags != 0;
}

static int musl_mlock_range_check(unsigned long addr, unsigned long len) {
    if (!addr || len == 0) {
        return -EINVAL;
    }
    if (addr + len < addr) {
        return -ENOMEM;
    }
    if (addr >= (1UL << 47)) {
        return -ENOMEM;
    }
    return 0;
}

#define OA_MUSL_FLOCK_MAX 16
typedef struct {
    int used;
    int pid;
    int fd;
    int type;
    long long start;
    long long len;
} oa_musl_flock_t;

static oa_musl_flock_t g_musl_locks[OA_MUSL_FLOCK_MAX];

static int musl_flock_conflict(int pid, int fd, int type, long long start,
                               long long len, oa_musl_flock_t *out) {
    long long end = len == 0 ? 0x7fffffffffffffffLL : start + len;
    for (int i = 0; i < OA_MUSL_FLOCK_MAX; i++) {
        oa_musl_flock_t *l = &g_musl_locks[i];
        if (!l->used || l->fd != fd || l->pid == pid ||
            l->type == F_UNLCK) {
            continue;
        }
        long long lend = l->len == 0 ? 0x7fffffffffffffffLL
                                     : l->start + l->len;
        if (start >= lend || end <= l->start) {
            continue;
        }
        if (l->type == F_WRLCK || type == F_WRLCK) {
            if (out) {
                *out = *l;
            }
            return 1;
        }
    }
    return 0;
}

static int musl_flock_apply(int pid, int fd, int type, long long start,
                            long long len) {
    for (int i = 0; i < OA_MUSL_FLOCK_MAX; i++) {
        oa_musl_flock_t *l = &g_musl_locks[i];
        if (l->used && l->pid == pid && l->fd == fd) {
            l->used = 0;
        }
    }
    if (type == F_UNLCK) {
        return 0;
    }
    for (int i = 0; i < OA_MUSL_FLOCK_MAX; i++) {
        oa_musl_flock_t *l = &g_musl_locks[i];
        if (!l->used) {
            l->used = 1;
            l->pid = pid;
            l->fd = fd;
            l->type = type;
            l->start = start;
            l->len = len;
            return 0;
        }
    }
    return -ENOLCK;
}

static long stat_from_oa(struct stat *st, const oa_stat_t *oa) {
    if (!st || !oa) {
        return -EINVAL;
    }
    memset(st, 0, sizeof(*st));
    unsigned int default_mode =
        oa->type == 2 ? 0755U : (oa->type == 3 ? 0777U : 0644U);
    unsigned int mode = oa->mode ? oa->mode : default_mode;
    unsigned int type_mode = S_IFREG;
    if (oa->type == 2) {
        type_mode = S_IFDIR;
    } else if (oa->type == 3) {
        type_mode = S_IFLNK;
    } else if (oa->type == 4) {
        type_mode = S_IFIFO;
    } else if (oa->type == 5) {
        type_mode = S_IFCHR;
    }
    st->st_mode = type_mode | (mode & 07777U);
    st->st_dev = 1;
    st->st_ino = oa->ino ? (ino_t)oa->ino : 1;
    st->st_nlink = oa->type == 2 ? 2 : 1;
    st->st_uid = oa->uid;
    st->st_gid = oa->gid;
    st->st_size = (off_t)oa->size;
    st->st_atime = (time_t)oa->atime;
    st->st_mtime = (time_t)oa->mtime;
    st->st_ctime = (time_t)oa->ctime;
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((oa->size + 511UL) / 512UL);
    return 0;
}

#define OA_MUSL_MAX_FD 40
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

int musl_fd_open_flags(int fd, int *out) {
    musl_fd_meta_init();
    if (fd < 0 || fd >= OA_MUSL_MAX_FD) {
        return -EBADF;
    }
    if (!g_musl_fd_meta[fd].used) {
        return -EBADF;
    }
    if (out) {
        *out = (int)g_musl_fd_meta[fd].flags;
    }
    return 0;
}

static int musl_fd_valid(int fd) {
    if (fd < 0) {
        return 0;
    }
    if (fd <= 2) {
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

#define OA_MUSL_EXEC_MAX_FD 16
#define OA_MUSL_EXEC_STATE_MAX 128

static void musl_exec_path(char *out, unsigned long cap) {
    static const char prefix[] = "/tmp/.oaexec-";
    unsigned long pos = 0;
    while (prefix[pos] && pos + 1 < cap) {
        out[pos] = prefix[pos];
        pos++;
    }
    long pid = oa_getpid();
    if (pid < 0) {
        pid = 0;
    }
    char digits[16];
    int n = 0;
    if (pid == 0) {
        digits[n++] = '0';
    }
    while (pid > 0 && n < (int)sizeof(digits)) {
        digits[n++] = (char)('0' + (pid % 10));
        pid /= 10;
    }
    while (n > 0 && pos + 1 < cap) {
        out[pos++] = digits[--n];
    }
    out[pos] = 0;
}

static void musl_exec_put32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xffU);
    p[1] = (unsigned char)((v >> 8) & 0xffU);
    p[2] = (unsigned char)((v >> 16) & 0xffU);
    p[3] = (unsigned char)((v >> 24) & 0xffU);
}

static unsigned int musl_exec_get32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void musl_exec_put64(unsigned char *p, uint64_t v) {
    musl_exec_put32(p, (unsigned int)(v & 0xffffffffULL));
    musl_exec_put32(p + 4, (unsigned int)(v >> 32));
}

static uint64_t musl_exec_get64(const unsigned char *p) {
    uint64_t lo = musl_exec_get32(p);
    uint64_t hi = musl_exec_get32(p + 4);
    return lo | (hi << 32);
}

static int musl_exec_write_all(int fd, const void *buf, unsigned long len) {
    const unsigned char *p = (const unsigned char *)buf;
    while (len > 0) {
        long n = oa_write(fd, p, len);
        if (n <= 0) {
            return -1;
        }
        p += n;
        len -= (unsigned long)n;
    }
    return 0;
}

static int musl_exec_read_all(int fd, void *buf, unsigned long len) {
    unsigned char *p = (unsigned char *)buf;
    while (len > 0) {
        long n = oa_read(fd, p, len);
        if (n <= 0) {
            return -1;
        }
        p += n;
        len -= (unsigned long)n;
    }
    return 0;
}

void musl_exec_prepare(void) {
    musl_fd_meta_init();
    char path[64];
    musl_exec_path(path, sizeof(path));
    int fd = (int)oa_open(path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (fd < 0) {
        return;
    }
    char cwd[OA_MUSL_EXEC_STATE_MAX];
    cwd[0] = 0;
    long crc = oa_getcwd(cwd, sizeof(cwd));
    if (crc < 0 || cwd[0] != '/') {
        cwd[0] = '/';
        cwd[1] = 0;
    }
    cwd[OA_MUSL_EXEC_STATE_MAX - 1] = 0;
    unsigned long cwd_len = 0;
    while (cwd[cwd_len]) {
        cwd_len++;
    }
    unsigned int count = 0;
    for (int f = 3; f < OA_MUSL_EXEC_MAX_FD && f < OA_MUSL_MAX_FD; f++) {
        if (g_musl_fd_meta[f].used && musl_fd_valid(f)) {
            count++;
        }
    }
    int ok = 1;
    unsigned char hdr[8];
    hdr[0] = 'O';
    hdr[1] = 'A';
    hdr[2] = 'X';
    hdr[3] = '1';
    musl_exec_put32(hdr + 4, (unsigned int)cwd_len);
    unsigned char cnt[4];
    musl_exec_put32(cnt, count);
    if (musl_exec_write_all(fd, hdr, sizeof(hdr)) != 0 ||
        musl_exec_write_all(fd, cwd, cwd_len) != 0 ||
        musl_exec_write_all(fd, cnt, sizeof(cnt)) != 0) {
        ok = 0;
    }
    for (int f = 3; ok && f < OA_MUSL_EXEC_MAX_FD && f < OA_MUSL_MAX_FD;
         f++) {
        if (!g_musl_fd_meta[f].used || !musl_fd_valid(f)) {
            continue;
        }
        unsigned long plen = 0;
        while (g_musl_fd_meta[f].path[plen] &&
               plen < OA_MUSL_EXEC_STATE_MAX) {
            plen++;
        }
        unsigned char rec[24];
        musl_exec_put32(rec, (unsigned int)f);
        musl_exec_put32(rec + 4, (unsigned int)g_musl_fd_meta[f].flags);
        musl_exec_put32(rec + 8, g_musl_fd_meta[f].cloexec ? 1U : 0U);
        musl_exec_put64(rec + 12, (uint64_t)oa_exec_fd_cursor(f));
        musl_exec_put32(rec + 20, (unsigned int)plen);
        if (musl_exec_write_all(fd, rec, sizeof(rec)) != 0 ||
            (plen && musl_exec_write_all(fd, g_musl_fd_meta[f].path,
                                         plen) != 0)) {
            ok = 0;
        }
    }
    (void)oa_close(fd);
    if (!ok) {
        (void)oa_unlink(path);
    }
}

void musl_exec_abort(void) {
    char path[64];
    musl_exec_path(path, sizeof(path));
    (void)oa_unlink(path);
}

void musl_exec_restore(void) {
    musl_fd_meta_init();
    char path[64];
    musl_exec_path(path, sizeof(path));
    int fd = (int)oa_open(path, O_RDONLY, 0);
    if (fd < 0) {
        return;
    }
    unsigned char hdr[8];
    if (musl_exec_read_all(fd, hdr, sizeof(hdr)) != 0 || hdr[0] != 'O' ||
        hdr[1] != 'A' || hdr[2] != 'X' || hdr[3] != '1') {
        (void)oa_close(fd);
        (void)oa_unlink(path);
        return;
    }
    unsigned int cwd_len = musl_exec_get32(hdr + 4);
    if (cwd_len > OA_MUSL_EXEC_STATE_MAX) {
        (void)oa_close(fd);
        (void)oa_unlink(path);
        return;
    }
    char cwd[OA_MUSL_EXEC_STATE_MAX + 1];
    if (cwd_len && musl_exec_read_all(fd, cwd, cwd_len) != 0) {
        (void)oa_close(fd);
        (void)oa_unlink(path);
        return;
    }
    cwd[cwd_len] = 0;
    unsigned char cnt[4];
    if (musl_exec_read_all(fd, cnt, sizeof(cnt)) != 0) {
        (void)oa_close(fd);
        (void)oa_unlink(path);
        return;
    }
    unsigned int count = musl_exec_get32(cnt);
    if (count > (unsigned int)OA_MUSL_MAX_FD) {
        (void)oa_close(fd);
        (void)oa_unlink(path);
        return;
    }
    int ok = 1;
    for (unsigned int i = 0; i < count && ok; i++) {
        unsigned char rec[24];
        if (musl_exec_read_all(fd, rec, sizeof(rec)) != 0) {
            ok = 0;
            break;
        }
        unsigned int f = musl_exec_get32(rec);
        unsigned int flags = musl_exec_get32(rec + 4);
        unsigned int cloexec = musl_exec_get32(rec + 8);
        uint64_t cursor = musl_exec_get64(rec + 12);
        unsigned int plen = musl_exec_get32(rec + 20);
        if (f < 3 || f >= OA_MUSL_EXEC_MAX_FD ||
            plen > OA_MUSL_EXEC_STATE_MAX) {
            ok = 0;
            break;
        }
        char pbuf[OA_MUSL_EXEC_STATE_MAX + 1];
        if (plen && musl_exec_read_all(fd, pbuf, plen) != 0) {
            ok = 0;
            break;
        }
        pbuf[plen] = 0;
        if (cloexec) {
            (void)oa_close((int)f);
            musl_fd_meta_clear((int)f);
        } else {
            oa_exec_fd_restore((int)f, pbuf, (unsigned long)cursor);
            musl_fd_meta_set((int)f, (int)flags, 0, pbuf);
        }
    }
    (void)oa_close(fd);
    (void)oa_unlink(path);
    if (ok && cwd[0] == '/') {
        (void)oa_chdir(cwd);
    }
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
    if (flags & O_CREAT) {
        mode = (int)((unsigned int)mode & ~g_musl_umask);
    }
    long fd = oa_open(abs, flags, mode);
    if (fd >= 0) {
        musl_fd_meta_set((int)fd, flags, (flags & O_CLOEXEC) != 0, abs);
    }
    return fd;
}

long musl_resolve_at(int dirfd, const char *path, char *out,
                     unsigned long cap) {
    return musl_at_resolve(dirfd, path, out, cap);
}

long musl_fd_path_for_exec(int fd, char *out, unsigned long cap) {
    musl_fd_meta_init();
    if (!out || cap < 2 || fd < 0 || fd >= OA_MUSL_MAX_FD ||
        !g_musl_fd_meta[fd].used || !g_musl_fd_meta[fd].path[0]) {
        return -EBADF;
    }
    unsigned long n = 0;
    while (g_musl_fd_meta[fd].path[n] && n + 1 < cap) {
        out[n] = g_musl_fd_meta[fd].path[n];
        n++;
    }
    if (g_musl_fd_meta[fd].path[n]) {
        return -ENAMETOOLONG;
    }
    out[n] = 0;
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

static int musl_fd_is_pipe(int fd) {
    oa_stat_t st;
    return oa_fstat(fd, &st) == 0 && st.type == 4;
}

static int musl_pipe_ready(int fd, int want_out) {
    int bits = oa_fd_poll(fd);
    if (bits < 0) {
        return 1;
    }
    if (want_out) {
        return (bits & (OA_POLLOUT | OA_POLLERR)) != 0;
    }
    return (bits & (OA_POLLIN | OA_POLLHUP | OA_POLLERR)) != 0;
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
        stx.ino = st.ino ? (unsigned long long)st.ino : 1ULL;
        stx.size = st.size;
        stx.blocks = (st.size + 511UL) / 512UL;
        unsigned int default_mode =
            st.type == 2 ? 0755U : (st.type == 3 ? 0777U : 0644U);
        unsigned int mode = st.mode ? st.mode : default_mode;
        unsigned int type_mode = S_IFREG;
        if (st.type == 2) {
            type_mode = S_IFDIR;
        } else if (st.type == 3) {
            type_mode = S_IFLNK;
        } else if (st.type == 4) {
            type_mode = S_IFIFO;
        } else if (st.type == 5) {
            type_mode = S_IFCHR;
        }
        stx.mode = (unsigned short)(type_mode | (mode & 07777U));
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
            oa_fd_set_nonblock(fd, (status & (unsigned long)O_NONBLOCK) != 0);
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
            long long start = (long long)fl->l_start;
            long long len = (long long)fl->l_len;
            oa_musl_flock_t hit;
            if (musl_flock_conflict((int)oa_getpid(), fd, fl->l_type,
                                    start, len, &hit)) {
                fl->l_type = (short)hit.type;
                fl->l_whence = SEEK_SET;
                fl->l_start = (off_t)hit.start;
                fl->l_len = (off_t)hit.len;
                fl->l_pid = (pid_t)hit.pid;
            } else {
                fl->l_type = F_UNLCK;
            }
            return 0;
        }
#endif
#ifdef F_SETLK
        case F_SETLK:
#endif
#ifdef F_SETLKW
        case F_SETLKW:
#endif
        {
            struct flock *fl = (struct flock *)(unsigned long)arg;
            if (!fl) {
                return -EFAULT;
            }
            int cur_pid = (int)oa_getpid();
            long long start = (long long)fl->l_start;
            long long len = (long long)fl->l_len;
            if (fl->l_type != F_UNLCK &&
                musl_flock_conflict(cur_pid, fd, fl->l_type, start, len,
                                    0)) {
                return -EAGAIN;
            }
            return musl_flock_apply(cur_pid, fd, fl->l_type, start, len);
        }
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
    case SYS_syncfs: {
        int fd = (int)a0;
        if (!musl_fd_valid(fd)) {
            return -EBADF;
        }
        long rc = oa_fsync(fd);
        return rc < 0 ? rc : 0;
    }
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
    case SYS_splice: {
        int fd_in = (int)a0;
        long long *off_in = (long long *)(unsigned long)a1;
        int fd_out = (int)a2;
        long long *off_out = (long long *)(unsigned long)a3;
        unsigned long len = (unsigned long)a4;
        int flags = (int)a5;
        if (flags & ~(SPLICE_F_MOVE | SPLICE_F_NONBLOCK | SPLICE_F_MORE |
                      SPLICE_F_GIFT)) {
            return -EINVAL;
        }
        if (len == 0) {
            return 0;
        }
        if ((off_in && *off_in < 0) || (off_out && *off_out < 0)) {
            return -EINVAL;
        }
        if (flags & SPLICE_F_NONBLOCK) {
            if (musl_fd_is_pipe(fd_in) && !musl_pipe_ready(fd_in, 0)) {
                return -EAGAIN;
            }
            if (musl_fd_is_pipe(fd_out) && !musl_pipe_ready(fd_out, 1)) {
                return -EAGAIN;
            }
        }
        long long ino = off_in ? *off_in : -1;
        long long oo = off_out ? *off_out : -1;
        long rc = musl_copy_range(fd_in, ino, off_in != 0, fd_out, oo,
                                  off_out != 0, len);
        if (rc > 0) {
            if (off_in) {
                *off_in = ino + rc;
            }
            if (off_out) {
                *off_out = oo + rc;
            }
        }
        return rc;
    }
    case SYS_tee: {
        int src = (int)a0;
        int dst = (int)a1;
        unsigned long len = (unsigned long)a2;
        int flags = (int)a3;
        if (flags & ~(SPLICE_F_MOVE | SPLICE_F_NONBLOCK | SPLICE_F_MORE |
                      SPLICE_F_GIFT)) {
            return -EINVAL;
        }
        oa_stat_t st;
        long rc = oa_fstat(src, &st);
        if (rc < 0) {
            return rc;
        }
        if (st.type != 4) {
            return -EINVAL;
        }
        rc = oa_fstat(dst, &st);
        if (rc < 0) {
            return rc;
        }
        if (st.type != 4) {
            return -EINVAL;
        }
        return oa_tee(src, dst, len, (flags & SPLICE_F_NONBLOCK) != 0);
    }
    case SYS_vmsplice: {
        int fd = (int)a0;
        const struct iovec *iov = (const struct iovec *)(unsigned long)a1;
        unsigned long cnt = (unsigned long)a2;
        int flags = (int)a3;
        if (cnt > 1024) {
            return -EINVAL;
        }
        if (!iov && cnt > 0) {
            return -EFAULT;
        }
        if (flags & ~(SPLICE_F_MOVE | SPLICE_F_NONBLOCK | SPLICE_F_MORE |
                      SPLICE_F_GIFT)) {
            return -EINVAL;
        }
        oa_stat_t st;
        long frc = oa_fstat(fd, &st);
        if (frc < 0) {
            return frc;
        }
        if (st.type != 4) {
            return -EBADF;
        }
        if ((flags & SPLICE_F_NONBLOCK) && !musl_pipe_ready(fd, 1)) {
            return -EAGAIN;
        }
        long total = 0;
        for (unsigned long i = 0; i < cnt; i++) {
            const unsigned char *base =
                (const unsigned char *)iov[i].iov_base;
            unsigned long len = iov[i].iov_len;
            if ((long)len < 0) {
                return total > 0 ? total : -EINVAL;
            }
            if (!base && len > 0) {
                return total > 0 ? total : -EFAULT;
            }
            unsigned long done = 0;
            while (done < len) {
                long n = oa_write(fd, base + done, len - done);
                if (n <= 0) {
                    return total > 0 ? total : n;
                }
                done += (unsigned long)n;
                total += n;
            }
        }
        return total;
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
        unsigned long old = g_musl_umask;
        g_musl_umask = (unsigned long)a0 & 0777UL;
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
            (void)oa_close(fds[0]);
            (void)oa_close(fds[1]);
            return -EFAULT;
        }
        out[0] = fds[0];
        out[1] = fds[1];
        musl_fd_meta_set(fds[0], (int)a1 & O_NONBLOCK,
                         ((int)a1 & O_CLOEXEC) != 0, 0);
        musl_fd_meta_set(fds[1], 1 | ((int)a1 & O_NONBLOCK),
                         ((int)a1 & O_CLOEXEC) != 0, 0);
        if ((int)a1 & O_NONBLOCK) {
            oa_fd_set_nonblock(fds[0], 1);
            oa_fd_set_nonblock(fds[1], 1);
        }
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
        return oa_ioctl(fd, (unsigned long)a1,
                        (void *)(uintptr_t)a2);
    }
    case SYS_flock:
        if (!musl_fd_valid((int)a0)) {
            return -EBADF;
        }
        return 0;
    case SYS_mknodat: {
        const char *path = (const char *)a1;
        if (!path) {
            return -EFAULT;
        }
        unsigned int type = (unsigned int)a2 & S_IFMT;
        if (type != 0 && type != S_IFREG) {
            return -EOPNOTSUPP;
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc = musl_at_resolve((int)a0, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        long fd = oa_open(abs, O_CREAT | O_EXCL | O_RDWR,
                          (int)((unsigned int)a2 & 07777U));
        if (fd < 0) {
            return fd;
        }
        return oa_close((int)fd);
    }
    case SYS_statfs:
    case SYS_fstatfs: {
        struct statfs *out = (struct statfs *)(unsigned long)a1;
        if (!out) {
            return -EFAULT;
        }
        if (nr == SYS_statfs) {
            char abs[OA_MUSL_PATH_MAX];
            int arc = musl_at_resolve(AT_FDCWD, (const char *)a0, abs,
                                      sizeof(abs));
            if (arc != 0) {
                return arc;
            }
            oa_stat_t st;
            long rc = oa_stat(abs, &st);
            if (rc < 0) {
                return rc;
            }
        } else if (!musl_fd_valid((int)a0)) {
            return -EBADF;
        }
        memset(out, 0, sizeof(*out));
        out->f_type = 0x01021994UL;
        out->f_bsize = 4096;
        out->f_frsize = 4096;
        out->f_blocks = 65536;
        out->f_bfree = 32768;
        out->f_bavail = 32768;
        out->f_files = 24;
        out->f_ffree = 16;
        out->f_namelen = 31;
        return 0;
    }
    case SYS_fallocate: {
        int fd = (int)a0;
        int mode = (int)a1;
        long offset = (long)a2;
        long len = (long)a3;
        if (!musl_fd_valid(fd)) {
            return -EBADF;
        }
        if (mode & ~0x07) {
            return -EOPNOTSUPP;
        }
        if (offset < 0 || len <= 0) {
            return -EINVAL;
        }
        if ((mode & 0x02) && !(mode & 0x01)) {
            return -EINVAL;
        }
        if (mode & 0x01) {
            return 0;
        }
        oa_stat_t st;
        long rc = oa_fstat(fd, &st);
        if (rc < 0) {
            return rc;
        }
        unsigned long long end = (unsigned long long)offset +
                                 (unsigned long long)len;
        if (end > (unsigned long long)st.size &&
            end <= (unsigned long long)LONG_MAX) {
            return oa_ftruncate(fd, (unsigned long)end);
        }
        return 0;
    }
    case SYS_fchdir: {
        int fd = (int)a0;
        musl_fd_meta_init();
        if (fd < 0 || fd >= OA_MUSL_MAX_FD ||
            !g_musl_fd_meta[fd].used || !g_musl_fd_meta[fd].path[0]) {
            return -EBADF;
        }
        return oa_chdir(g_musl_fd_meta[fd].path);
    }
    case SYS_preadv:
    case SYS_pwritev:
    case SYS_preadv2:
    case SYS_pwritev2: {
        int fd = (int)a0;
        const struct iovec *iov = (const struct iovec *)(unsigned long)a1;
        int count = (int)a2;
        long long off = (long long)(unsigned int)a3 |
                        ((long long)(unsigned int)a4 << 32);
        int write = nr == SYS_pwritev || nr == SYS_pwritev2;
        if ((nr == SYS_preadv2 || nr == SYS_pwritev2) && a5 != 0) {
            return -EOPNOTSUPP;
        }
        return musl_iov_at(fd, iov, count, off, write);
    }
    case SYS_sendfile: {
        int out_fd = (int)a0;
        int in_fd = (int)a1;
        long long *offset = (long long *)(unsigned long)a2;
        long count = (long)a3;
        if (count < 0) {
            return -EINVAL;
        }
        if (offset) {
            long long off = *offset;
            long rc = musl_copy_range(in_fd, off, 1, out_fd, -1, 0,
                                      (unsigned long)count);
            if (rc > 0) {
                *offset = off + rc;
            }
            return rc;
        }
        return musl_copy_range(in_fd, -1, 0, out_fd, -1, 0,
                               (unsigned long)count);
    }
    case SYS_copy_file_range: {
        int in_fd = (int)a0;
        long long *in_off = (long long *)(unsigned long)a1;
        int out_fd = (int)a2;
        long long *out_off = (long long *)(unsigned long)a3;
        long len = (long)a4;
        if ((int)a5 != 0 || len < 0) {
            return (int)a5 != 0 ? -EOPNOTSUPP : -EINVAL;
        }
        long long io = in_off ? *in_off : -1;
        long long oo = out_off ? *out_off : -1;
        long rc = musl_copy_range(in_fd, io, in_off != 0, out_fd, oo,
                                  out_off != 0, (unsigned long)len);
        if (rc > 0) {
            if (in_off) {
                *in_off = io + rc;
            }
            if (out_off) {
                *out_off = oo + rc;
            }
        }
        return rc;
    }
    case SYS_renameat2: {
        const char *oldpath = (const char *)a1;
        const char *newpath = (const char *)a3;
        long flags = a4;
        if (!oldpath || !newpath) {
            return -EFAULT;
        }
        if (flags & ~1L) {
            return -EINVAL;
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
        if (flags & 1L) {
            oa_stat_t st;
            if (oa_stat(newabs, &st) == 0) {
                return -EEXIST;
            }
        }
        return oa_rename(oldabs, newabs);
    }
    case SYS_faccessat2: {
        int dirfd = (int)a0;
        const char *path = (const char *)a1;
        int flags = (int)a3;
        if (!path) {
            return -EFAULT;
        }
        if (flags & ~(0x200 | 0x100 | 0x1000)) {
            return -EINVAL;
        }
        char abs[OA_MUSL_PATH_MAX];
        int rc = musl_at_resolve(dirfd, path, abs, sizeof(abs));
        if (rc != 0) {
            return rc;
        }
        oa_stat_t st;
        long src;
        if (flags & 0x100) {
            src = oa_lstat(abs, &st);
        } else {
            src = oa_stat(abs, &st);
        }
        return src < 0 ? src : 0;
    }
    case SYS_openat2: {
        int dirfd = (int)a0;
        const char *path = (const char *)a1;
        const void *howp = (const void *)(unsigned long)a2;
        unsigned long size = (unsigned long)a3;
        if (!path || !howp) {
            return -EFAULT;
        }
        if (size < 24 || size > 4096) {
            return -EINVAL;
        }
        struct {
            unsigned long long flags;
            unsigned long long mode;
            unsigned long long resolve;
        } how;
        memcpy(&how, howp, sizeof(how));
        if (how.resolve & ~0x3fULL) {
            return -EINVAL;
        }
        return musl_do_openat(dirfd, path, (int)how.flags, (int)how.mode);
    }
    case SYS_close_range: {
        long first = (long)a0;
        long last = (long)a1;
        long flags = (long)a2;
        if (flags & ~6L) {
            return -EINVAL;
        }
        if (first < 0) {
            first = 0;
        }
        if (last > OA_MUSL_MAX_FD - 1) {
            last = OA_MUSL_MAX_FD - 1;
        }
        if (first > last) {
            return 0;
        }
        for (long fd = first; fd <= last; fd++) {
            if (!musl_fd_valid((int)fd)) {
                continue;
            }
            if (flags & 4L) {
                musl_fd_meta_set((int)fd, 0, 1, 0);
            } else {
                (void)oa_close((int)fd);
                musl_fd_meta_clear((int)fd);
            }
        }
        return 0;
    }
    case SYS_utimensat: {
        int dirfd = (int)a0;
        const char *path = (const char *)a1;
        int flags = (int)a3;
        if (flags & ~(0x100 | 0x1000)) {
            return -EINVAL;
        }
        if (!path) {
            return -EFAULT;
        }
        if (path[0] == 0) {
            return dirfd >= 0 && musl_fd_valid(dirfd) ? 0 : -EBADF;
        }
        char abs[OA_MUSL_PATH_MAX];
        int arc = musl_at_resolve(dirfd, path, abs, sizeof(abs));
        if (arc != 0) {
            return arc;
        }
        oa_stat_t st;
        long rc = (flags & 0x100) ? oa_lstat(abs, &st)
                                  : oa_stat(abs, &st);
        return rc < 0 ? rc : 0;
    }
    case SYS_mlock:
    case SYS_mlock2: {
        if (nr == SYS_mlock2 && (a2 & ~1L) != 0) {
            return -EINVAL;
        }
        int vrc = musl_mlock_range_check((unsigned long)a0,
                                         (unsigned long)a1);
        if (vrc != 0) {
            return vrc;
        }
        if (__oa_musl_euid() != 0 && __oa_musl_memlock_cur() == 0) {
            return -EPERM;
        }
        return 0;
    }
    case SYS_munlock: {
        int vrc = musl_mlock_range_check((unsigned long)a0,
                                         (unsigned long)a1);
        return vrc != 0 ? vrc : 0;
    }
    case SYS_mlockall: {
        unsigned long flags = (unsigned long)a0;
        if (flags == 0 || (flags & ~(MCL_CURRENT | MCL_FUTURE)) != 0) {
            return -EINVAL;
        }
        if (__oa_musl_euid() != 0 && __oa_musl_memlock_cur() == 0) {
            return -EPERM;
        }
        g_musl_mlock_flags |= (int)flags;
        return 0;
    }
    case SYS_munlockall:
        g_musl_mlock_flags = 0;
        return 0;
    case SYS_mincore: {
        unsigned long addr = (unsigned long)a0;
        unsigned long len = (unsigned long)a1;
        unsigned char *vec = (unsigned char *)(unsigned long)a2;
        if (!addr || (addr & 4095UL) != 0 || len == 0 || !vec) {
            return -EINVAL;
        }
        unsigned long pages = (len + 4095UL) / 4096UL;
        if (pages > 65536UL) {
            return -ENOMEM;
        }
        memset(vec, 1, pages);
        return 0;
    }
    case SYS_remap_file_pages:
        if (!a0 || (a0 & 4095L) != 0 || a1 <= 0) {
            return -EINVAL;
        }
        return 0;
    case SYS_pkey_mprotect:
        if (a3 < 0 || a3 > 15) {
            return -EINVAL;
        }
        return oa_mprotect_ex((void *)(unsigned long)a0,
                              (unsigned long)a1, (int)a2);
    case SYS_pkey_alloc:
        if (a0 != 0 || a1 != 0) {
            return -EINVAL;
        }
        if (g_musl_pkey_next > 15) {
            return -ENOSPC;
        }
        return (long)g_musl_pkey_next++;
    case SYS_pkey_free:
        if (a0 < 1 || a0 > 15) {
            return -EINVAL;
        }
        return 0;
    case SYS_memfd_create: {
        static unsigned long seq;
        const char *name = (const char *)(unsigned long)a0;
        long flags = a1;
        if (!name || (flags & ~7L) != 0) {
            return -EINVAL;
        }
        char path[64];
        unsigned long pid = (unsigned long)oa_getpid();
        unsigned long n = (unsigned long)seq++;
        unsigned long pos = 0;
        const char *prefix = "/memfd-";
        for (unsigned long i = 0; prefix[i]; i++) {
            path[pos++] = prefix[i];
        }
        char num[24];
        int nlen = 0;
        if (pid == 0) {
            num[nlen++] = '0';
        }
        while (pid) {
            num[nlen++] = (char)('0' + pid % 10);
            pid /= 10;
        }
        while (nlen > 0) {
            path[pos++] = num[--nlen];
        }
        path[pos++] = '-';
        nlen = 0;
        if (n == 0) {
            num[nlen++] = '0';
        }
        while (n) {
            num[nlen++] = (char)('0' + n % 10);
            n /= 10;
        }
        while (nlen > 0) {
            path[pos++] = num[--nlen];
        }
        path[pos] = 0;
        long fd = oa_open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) {
            musl_fd_meta_set((int)fd, O_RDWR, (flags & 1L) != 0, path);
        }
        return fd;
    }
    case SYS_epoll_pwait2: {
        int epfd = (int)a0;
        struct epoll_event *events =
            (struct epoll_event *)(unsigned long)a1;
        int maxevents = (int)a2;
        const struct timespec *ts =
            (const struct timespec *)(unsigned long)a3;
        if (!events || maxevents <= 0 || maxevents > 8) {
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
            timeout = ms > 0x7fffffffLL ? 0x7fffffffL : (long)ms;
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
    case SYS_signalfd4: {
        int fd = (int)a0;
        const void *sigs = (const void *)(unsigned long)a1;
        unsigned long size = (unsigned long)a2;
        int flags = (int)a3;
        if (size != 8) {
            return -EINVAL;
        }
        if (!sigs || fd < -1) {
            return -EFAULT;
        }
        unsigned long mask = 0;
        memcpy(&mask, sigs, sizeof(mask));
        if (flags & ~(O_NONBLOCK | O_CLOEXEC)) {
            return -EINVAL;
        }
        long rc = oa_signalfd(fd, mask, flags);
        if (rc >= 0) {
            musl_fd_meta_set((int)rc, flags, (flags & O_CLOEXEC) != 0, "");
        }
        return rc;
    }
    case SYS_eventfd2: {
        long fd = oa_eventfd2((unsigned int)a0, (int)a1);
        if (fd >= 0) {
            musl_fd_meta_set((int)fd, (int)a1,
                             ((int)a1 & O_CLOEXEC) != 0, 0);
        }
        return fd;
    }
    case SYS_timerfd_create: {
        long fd = oa_timerfd_create((int)a0, (int)a1);
        if (fd >= 0) {
            musl_fd_meta_set((int)fd, (int)a1,
                             ((int)a1 & O_CLOEXEC) != 0, 0);
        }
        return fd;
    }
    case SYS_timerfd_settime: {
        int fd = (int)a0;
        const struct itimerspec *newv =
            (const struct itimerspec *)(unsigned long)a2;
        struct itimerspec *oldv =
            (struct itimerspec *)(unsigned long)a3;
        if (!newv) {
            return -EFAULT;
        }
        oa_itimerspec_t n;
        oa_itimerspec_t o;
        memset(&n, 0, sizeof(n));
        n.it_interval.tv_sec = (long long)newv->it_interval.tv_sec;
        n.it_interval.tv_nsec = (long long)newv->it_interval.tv_nsec;
        n.it_value.tv_sec = (long long)newv->it_value.tv_sec;
        n.it_value.tv_nsec = (long long)newv->it_value.tv_nsec;
        long rc = oa_timerfd_settime(fd, (int)a1, &n, oldv ? &o : 0);
        if (rc == 0 && oldv) {
            memset(oldv, 0, sizeof(*oldv));
            oldv->it_interval.tv_sec = (time_t)o.it_interval.tv_sec;
            oldv->it_interval.tv_nsec = (long)o.it_interval.tv_nsec;
            oldv->it_value.tv_sec = (time_t)o.it_value.tv_sec;
            oldv->it_value.tv_nsec = (long)o.it_value.tv_nsec;
        }
        return rc;
    }
    case SYS_timerfd_gettime: {
        int fd = (int)a0;
        struct itimerspec *cur = (struct itimerspec *)(unsigned long)a1;
        if (!cur) {
            return -EFAULT;
        }
        oa_itimerspec_t c;
        long rc = oa_timerfd_gettime(fd, &c);
        if (rc == 0) {
            memset(cur, 0, sizeof(*cur));
            cur->it_interval.tv_sec = (time_t)c.it_interval.tv_sec;
            cur->it_interval.tv_nsec = (long)c.it_interval.tv_nsec;
            cur->it_value.tv_sec = (time_t)c.it_value.tv_sec;
            cur->it_value.tv_nsec = (long)c.it_value.tv_nsec;
        }
        return rc;
    }
    case SYS_cachestat: {
        int fd = (int)a0;
        const struct {
            unsigned long long off;
            unsigned long long len;
        } *range = (const void *)(unsigned long)a1;
        struct {
            unsigned long long nr_cache;
            unsigned long long nr_dirty;
            unsigned long long nr_writeback;
            unsigned long long nr_evicted;
            unsigned long long nr_recently_evicted;
        } *out = (void *)(unsigned long)a2;
        if (!range || !out) {
            return -EFAULT;
        }
        if (a3 != 0) {
            return -EINVAL;
        }
        if (!musl_fd_valid(fd)) {
            return -EBADF;
        }
        memset(out, 0, sizeof(*out));
        if (range->len > 0) {
            out->nr_cache = (range->len + 4095ULL) / 4096ULL;
        }
        return 0;
    }
    case SYS_kcmp: {
        int pid1 = (int)a0;
        int pid2 = (int)a1;
        int type = (int)a2;
        unsigned long idx1 = (unsigned long)a3;
        unsigned long idx2 = (unsigned long)a4;
        long self = oa_getpid();
        if (pid1 <= 0 || pid2 <= 0) {
            return -ESRCH;
        }
        if (pid1 != self || pid2 != self) {
            return -EPERM;
        }
        if (type == 0) { /* KCMP_FILE */
            musl_fd_meta_init();
            if (!musl_fd_valid((int)idx1) || !musl_fd_valid((int)idx2)) {
                return -EBADF;
            }
            if (idx1 == idx2) {
                return 0;
            }
            const char *p1 = idx1 < OA_MUSL_MAX_FD
                                 ? g_musl_fd_meta[idx1].path
                                 : "";
            const char *p2 = idx2 < OA_MUSL_MAX_FD
                                 ? g_musl_fd_meta[idx2].path
                                 : "";
            if (p1[0] && p2[0] && strcmp(p1, p2) == 0) {
                return 0;
            }
            return 1;
        }
        if (type >= 1 && type <= 6) {
            return 0;
        }
        return -EINVAL;
    }
    case SYS_setxattr:
    case SYS_lsetxattr:
    case SYS_fsetxattr:
    case SYS_getxattr:
    case SYS_lgetxattr:
    case SYS_fgetxattr:
    case SYS_listxattr:
    case SYS_llistxattr:
    case SYS_flistxattr:
    case SYS_removexattr:
    case SYS_lremovexattr:
    case SYS_fremovexattr:
        return -EOPNOTSUPP;
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
