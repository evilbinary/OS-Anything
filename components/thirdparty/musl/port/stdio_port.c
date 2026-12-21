/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * musl stdio syscall layer adapted to libuser oa_read/oa_write/oa_lseek/
 * oa_close.  Works unchanged with microkernel IPC, kernel-posix syscall and
 * direct libuser backends.
 */

#include "stdio_impl.h"

#include <errno.h>
#include <limits.h>
#include <string.h>

#include "libuser.h"

static long oa_result(long rc) {
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return rc;
}

size_t __stdio_write(FILE *f, const unsigned char *buf, size_t len) {
    const unsigned char *base = f->wbase;
    size_t first = (size_t)(f->wpos - f->wbase);
    size_t consumed_buf = 0;

    if (first == 0 && len == 0) {
        return 0;
    }
    while (first > 0) {
        long rc = oa_write(f->fd, base, (unsigned long)first);
        if (rc < 0) {
            f->wpos = f->wbase = f->wend = 0;
            f->flags |= F_ERR;
            return 0;
        }
        if (rc == 0) {
            f->wpos = f->wbase = f->wend = 0;
            f->flags |= F_ERR;
            return 0;
        }
        base += (size_t)rc;
        first -= (size_t)rc;
    }

    while (consumed_buf < len) {
        long rc = oa_write(f->fd, buf + consumed_buf,
                           (unsigned long)(len - consumed_buf));
        if (rc < 0) {
            f->wpos = f->wbase = f->wend = 0;
            f->flags |= F_ERR;
            return consumed_buf;
        }
        if (rc == 0) {
            f->wpos = f->wbase = f->wend = 0;
            f->flags |= F_ERR;
            return consumed_buf;
        }
        consumed_buf += (size_t)rc;
    }

    f->wend = f->buf + f->buf_size;
    f->wpos = f->wbase = f->buf;
    return len;
}

size_t __stdout_write(FILE *f, const unsigned char *buf, size_t len) {
    /* No termios/ioctl in libuser: keep stdout line-buffered as configured. */
    f->write = __stdio_write;
    return __stdio_write(f, buf, len);
}

size_t __stdio_read(FILE *f, unsigned char *buf, size_t len) {
    size_t main_len = len - (f->buf_size ? 1 : 0);
    if (main_len == 0) {
        long rc = oa_read(f->fd, buf, (unsigned long)len);
        if (rc <= 0) {
            f->flags |= rc ? F_ERR : F_EOF;
            return 0;
        }
        return (size_t)rc;
    }
    long rc = oa_read(f->fd, buf, (unsigned long)main_len);
    if (rc <= 0) {
        f->flags |= rc ? F_ERR : F_EOF;
        return 0;
    }
    size_t got = (size_t)rc;
    if (got < main_len || f->buf_size == 0) {
        return got;
    }
    long rc2 = oa_read(f->fd, f->buf, (unsigned long)f->buf_size);
    if (rc2 > 0) {
        size_t extra = (size_t)rc2;
        f->rpos = f->buf;
        f->rend = f->buf + extra;
        if (len > 0) {
            buf[len - 1] = *f->rpos++;
        }
        return len;
    }
    return got;
}

off_t __stdio_seek(FILE *f, off_t off, int whence) {
    long rc = oa_result(oa_lseek(f->fd, (long)off, whence));
    return (off_t)rc;
}

int __stdio_close(FILE *f) {
    return (int)oa_result(oa_close(f->fd));
}

int __lockfile(FILE *f) {
    (void)f;
    return 0;
}

void __unlockfile(FILE *f) {
    (void)f;
}
