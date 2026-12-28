/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent in-process pipe support.  Pipes are regular entries
 * in the unified libuser fd table (16..39) using pipe_ops.
 */

#include "libuser.h"
#include "libuser_fd.h"

#define OA_PIPE_MAX 4
#define OA_PIPE_ENDS 8
#define OA_PIPE_BUF 512
#define OA_PIPE_EBADF 9
#define OA_PIPE_EAGAIN 11
#define OA_PIPE_EINVAL 22
#define OA_PIPE_EMFILE 24
#define OA_PIPE_EPIPE 32

typedef struct {
    int used;
    int pipe;
    int write_end;
} oa_pipe_fd_t;

typedef struct {
    int used;
    int readers;
    int writers;
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned char buf[OA_PIPE_BUF];
} oa_pipe_t;

static oa_pipe_t g_oa_pipes[OA_PIPE_MAX];
static oa_pipe_fd_t g_oa_pipe_fds[OA_PIPE_ENDS];
static const oa_fd_ops_t pipe_ops;

extern long oa_syscall_pipe(int fds[2]) __attribute__((weak));

static oa_pipe_fd_t *oa_pipe_end(oa_fd_t *f) {
    return f ? (oa_pipe_fd_t *)f->priv : 0;
}

static long oa_pipe_read_impl(oa_fd_t *f, void *buf, unsigned long len) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used || !buf) {
        return -OA_PIPE_EINVAL;
    }
    if (entry->write_end) {
        return -OA_PIPE_EBADF;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    while (p->count == 0) {
        if (p->writers == 0) {
            return 0;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long n = len;
    if (n > p->count) {
        n = p->count;
    }
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        out[i] = p->buf[p->head];
        p->head = (p->head + 1U) % OA_PIPE_BUF;
        p->count--;
    }
    return (long)n;
}

static long oa_pipe_write_impl(oa_fd_t *f, const void *buf, unsigned long len) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -OA_PIPE_EBADF;
    }
    if (!entry->write_end) {
        return -OA_PIPE_EBADF;
    }
    if (!buf) {
        return -OA_PIPE_EINVAL;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    if (p->readers == 0) {
        return -OA_PIPE_EPIPE;
    }
    if (len == 0) {
        return 0;
    }
    while (p->count >= OA_PIPE_BUF) {
        if (p->readers == 0) {
            return -OA_PIPE_EPIPE;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long space = OA_PIPE_BUF - p->count;
    unsigned long n = len < space ? len : space;
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        p->buf[p->tail] = in[i];
        p->tail = (p->tail + 1U) % OA_PIPE_BUF;
        p->count++;
    }
    return (long)n;
}

static long oa_pipe_close_impl(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -OA_PIPE_EBADF;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    if (entry->write_end) {
        if (p->writers > 0) {
            p->writers--;
        }
    } else if (p->readers > 0) {
        p->readers--;
    }
    entry->used = 0;
    if (p->readers == 0 && p->writers == 0) {
        p->used = 0;
    }
    return 0;
}

static int oa_pipe_poll_impl(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -1;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    int events = 0;
    if (entry->write_end) {
        if (p->readers == 0) {
            events |= OA_POLLERR;
        } else if (p->count < OA_PIPE_BUF) {
            events |= OA_POLLOUT;
        }
    } else {
        if (p->count > 0) {
            events |= OA_POLLIN;
        }
        if (p->writers == 0) {
            events |= OA_POLLIN | OA_POLLHUP;
        }
    }
    return events;
}

static long oa_pipe_fstat_impl(oa_fd_t *f, oa_stat_t *st) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -OA_PIPE_EBADF;
    }
    if (!st) {
        return -14;
    }
    unsigned char *raw = (unsigned char *)st;
    for (unsigned long i = 0; i < sizeof(*st); i++) {
        raw[i] = 0;
    }
    st->type = 4;
    st->mode = 0600U;
    st->size = 0;
    return 0;
}

static long oa_pipe_dup_end(oa_fd_t *f, int newfd) {
    oa_pipe_fd_t *src = oa_pipe_end(f);
    if (!src || !src->used) {
        return -OA_PIPE_EBADF;
    }
    int end_slot = -1;
    for (int i = 0; i < OA_PIPE_ENDS; i++) {
        if (!g_oa_pipe_fds[i].used) {
            end_slot = i;
            break;
        }
    }
    if (end_slot < 0) {
        return -OA_PIPE_EMFILE;
    }
    oa_pipe_fd_t *dst = &g_oa_pipe_fds[end_slot];
    *dst = *src;
    oa_pipe_t *p = &g_oa_pipes[dst->pipe];
    if (dst->write_end) {
        p->writers++;
    } else {
        p->readers++;
    }
    int nfd = newfd < 0 ? oa_fd_alloc_virtual(&pipe_ops, dst)
                        : oa_fd_install_virtual(newfd, &pipe_ops, dst);
    if (nfd < 0) {
        if (dst->write_end) {
            p->writers--;
        } else {
            p->readers--;
        }
        dst->used = 0;
        return nfd;
    }
    return nfd;
}

static const oa_fd_ops_t pipe_ops = {
    .read = oa_pipe_read_impl,
    .write = oa_pipe_write_impl,
    .close = oa_pipe_close_impl,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_pipe_fstat_impl,
    .poll = oa_pipe_poll_impl,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_pipe_dup_end,
    .set_nonblock = 0,
};

long oa_pipe(int fds[2]) {
    if (!fds) {
        return -OA_PIPE_EINVAL;
    }
    if (oa_syscall_pipe) {
        long rc = oa_syscall_pipe(fds);
        if (rc == 0 || (rc != -38 && rc != -95)) {
            return rc;
        }
    }
    int pipe_idx = -1;
    for (int i = 0; i < OA_PIPE_MAX; i++) {
        if (!g_oa_pipes[i].used) {
            pipe_idx = i;
            break;
        }
    }
    if (pipe_idx < 0) {
        return -OA_PIPE_EMFILE;
    }
    int rend = -1;
    int wend = -1;
    for (int i = 0; i < OA_PIPE_ENDS; i++) {
        if (g_oa_pipe_fds[i].used) {
            continue;
        }
        if (rend < 0) {
            rend = i;
        } else {
            wend = i;
            break;
        }
    }
    if (rend < 0 || wend < 0) {
        return -OA_PIPE_EMFILE;
    }
    oa_pipe_t *p = &g_oa_pipes[pipe_idx];
    unsigned char *raw = (unsigned char *)p;
    for (unsigned long i = 0; i < sizeof(*p); i++) {
        raw[i] = 0;
    }
    p->used = 1;
    p->readers = 1;
    p->writers = 1;
    g_oa_pipe_fds[rend].used = 1;
    g_oa_pipe_fds[rend].pipe = pipe_idx;
    g_oa_pipe_fds[rend].write_end = 0;
    g_oa_pipe_fds[wend].used = 1;
    g_oa_pipe_fds[wend].pipe = pipe_idx;
    g_oa_pipe_fds[wend].write_end = 1;
    int rfd = oa_fd_alloc_virtual(&pipe_ops, &g_oa_pipe_fds[rend]);
    int wfd = oa_fd_alloc_virtual(&pipe_ops, &g_oa_pipe_fds[wend]);
    if (rfd < 0 || wfd < 0) {
        if (rfd >= 0) {
            (void)oa_close(rfd);
        }
        if (wfd >= 0) {
            (void)oa_close(wfd);
        }
        g_oa_pipe_fds[rend].used = 0;
        g_oa_pipe_fds[wend].used = 0;
        p->used = 0;
        return rfd < 0 ? rfd : wfd;
    }
    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

long oa_tee(int src_fd, int dst_fd, unsigned long len, int nonblock) {
    oa_fd_t *sf = oa_fd_slot(src_fd);
    oa_fd_t *df = oa_fd_slot(dst_fd);
    if (!sf || sf->ops != &pipe_ops || !df || df->ops != &pipe_ops) {
        return -OA_PIPE_EINVAL;
    }
    oa_pipe_fd_t *src = oa_pipe_end(sf);
    oa_pipe_fd_t *dst = oa_pipe_end(df);
    if (!src || !src->used || !dst || !dst->used ||
        src->write_end || !dst->write_end || src->pipe == dst->pipe) {
        return -OA_PIPE_EINVAL;
    }
    if (len == 0) {
        return 0;
    }
    oa_pipe_t *sp = &g_oa_pipes[src->pipe];
    oa_pipe_t *dp = &g_oa_pipes[dst->pipe];
    for (;;) {
        if (sp->count == 0) {
            if (sp->writers == 0) {
                return 0;
            }
            if (nonblock) {
                return -OA_PIPE_EAGAIN;
            }
            long rc = oa_sleep_ms(1);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
            continue;
        }
        if (dp->readers == 0) {
            return -OA_PIPE_EPIPE;
        }
        unsigned long space = OA_PIPE_BUF - dp->count;
        if (space == 0) {
            if (nonblock) {
                return -OA_PIPE_EAGAIN;
            }
            long rc = oa_sleep_ms(1);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
            continue;
        }
        unsigned long n = len;
        if (n > sp->count) {
            n = sp->count;
        }
        if (n > space) {
            n = space;
        }
        for (unsigned long i = 0; i < n; i++) {
            dp->buf[(dp->tail + i) % OA_PIPE_BUF] =
                sp->buf[(sp->head + i) % OA_PIPE_BUF];
        }
        dp->tail = (dp->tail + (unsigned int)n) % OA_PIPE_BUF;
        dp->count += (unsigned int)n;
        return (long)n;
    }
}
