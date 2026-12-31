/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent pipe support.  Pipes are regular entries in the
 * unified libuser fd table (16..39) using pipe_ops.  The pipe rings live
 * in an anonymous MAP_SHARED page so forked processes share data and
 * end-of-file reference counts.
 */

#include "libuser.h"
#include "libuser_fd.h"

#define OA_PIPE_MAX 8
#define OA_PIPE_ENDS 16
#define OA_PIPE_PID_SLOTS 16
#define OA_PIPE_BUF 1024
#define OA_PIPE_EBADF 9
#define OA_PIPE_EAGAIN 11
#define OA_PIPE_EINVAL 22
#define OA_PIPE_EMFILE 24
#define OA_PIPE_EPIPE 32
#define OA_PIPE_EINTR 4

typedef struct {
    int used;
    int pipe;
    int write_end;
    int nonblock;
} oa_pipe_fd_t;

typedef struct {
    int pid;
    int readers;
    int writers;
} oa_pipe_pid_ref_t;

typedef struct {
    volatile int lock;
    volatile int used;
    volatile int readers;
    volatile int writers;
    oa_pipe_pid_ref_t refs[OA_PIPE_PID_SLOTS];
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned char buf[OA_PIPE_BUF];
} oa_pipe_t;

typedef struct {
    oa_pipe_t pipes[OA_PIPE_MAX];
} oa_pipe_shared_t;

static oa_pipe_fd_t g_oa_pipe_fds[OA_PIPE_ENDS];
static oa_pipe_shared_t g_oa_pipe_local;
static oa_pipe_shared_t *g_oa_pipe_shared;
static const oa_fd_ops_t pipe_ops;

extern long oa_syscall_pipe(int fds[2]) __attribute__((weak));

static oa_pipe_shared_t *oa_pipe_state(void) {
    if (g_oa_pipe_shared) {
        return g_oa_pipe_shared;
    }
    long addr = oa_mmap_shared(-1, sizeof(oa_pipe_shared_t), 0,
                               OA_PROT_READ | OA_PROT_WRITE);
    if (addr > 0) {
        g_oa_pipe_shared = (oa_pipe_shared_t *)(unsigned long)addr;
    } else {
        g_oa_pipe_shared = &g_oa_pipe_local;
    }
    return g_oa_pipe_shared;
}

static void oa_pipe_lock(oa_pipe_t *p) {
    int expected = 0;
    while (!__atomic_compare_exchange_n(&p->lock, &expected, 1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
        expected = 0;
    }
}

static void oa_pipe_unlock(oa_pipe_t *p) {
    __atomic_store_n(&p->lock, 0, __ATOMIC_RELEASE);
}

static void oa_pipe_ref_add_locked(oa_pipe_t *p, int pid, int write_end) {
    if (!p || pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_PIPE_PID_SLOTS; i++) {
        if (p->refs[i].pid == pid) {
            if (write_end) {
                p->refs[i].writers++;
            } else {
                p->refs[i].readers++;
            }
            return;
        }
        if (p->refs[i].pid == 0) {
            p->refs[i].pid = pid;
            p->refs[i].readers = write_end ? 0 : 1;
            p->refs[i].writers = write_end ? 1 : 0;
            return;
        }
    }
}

static void oa_pipe_ref_sub_locked(oa_pipe_t *p, int pid, int write_end) {
    if (!p || pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_PIPE_PID_SLOTS; i++) {
        if (p->refs[i].pid != pid) {
            continue;
        }
        if (write_end) {
            if (p->refs[i].writers > 0) {
                p->refs[i].writers--;
            }
        } else if (p->refs[i].readers > 0) {
            p->refs[i].readers--;
        }
        if (p->refs[i].readers == 0 && p->refs[i].writers == 0) {
            p->refs[i].pid = 0;
        }
        return;
    }
}

static void oa_pipe_prune_locked(oa_pipe_t *p) {
    if (!p) {
        return;
    }
    for (int i = 0; i < OA_PIPE_PID_SLOTS; i++) {
        int pid = p->refs[i].pid;
        if (pid <= 0) {
            continue;
        }
        if (oa_kill(pid, 0) == -3) {
            p->readers -= p->refs[i].readers;
            p->writers -= p->refs[i].writers;
            if (p->readers < 0) {
                p->readers = 0;
            }
            if (p->writers < 0) {
                p->writers = 0;
            }
            p->refs[i].pid = 0;
            p->refs[i].readers = 0;
            p->refs[i].writers = 0;
        }
    }
}

static oa_pipe_fd_t *oa_pipe_end(oa_fd_t *f) {
    return f ? (oa_pipe_fd_t *)f->priv : 0;
}

static oa_pipe_t *oa_pipe_of(const oa_pipe_fd_t *entry) {
    if (!entry || entry->pipe < 0 || entry->pipe >= OA_PIPE_MAX) {
        return 0;
    }
    return &oa_pipe_state()->pipes[entry->pipe];
}

static long oa_pipe_read_impl(oa_fd_t *f, void *buf, unsigned long len) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used || !buf) {
        return -OA_PIPE_EINVAL;
    }
    if (entry->write_end) {
        return -OA_PIPE_EBADF;
    }
    if (len == 0) {
        return 0;
    }
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!p) {
        return -OA_PIPE_EBADF;
    }
    for (;;) {
        oa_pipe_lock(p);
        oa_pipe_prune_locked(p);
        if (!p->used) {
            oa_pipe_unlock(p);
            return 0;
        }
        if (p->count > 0) {
            unsigned long n = len < p->count ? len : p->count;
            unsigned char *out = (unsigned char *)buf;
            for (unsigned long i = 0; i < n; i++) {
                out[i] = p->buf[p->head];
                p->head = (p->head + 1U) % OA_PIPE_BUF;
                p->count--;
            }
            oa_pipe_unlock(p);
            return (long)n;
        }
        if (p->writers == 0) {
            oa_pipe_unlock(p);
            return 0;
        }
        if (entry->nonblock) {
            oa_pipe_unlock(p);
            return -OA_PIPE_EAGAIN;
        }
        oa_pipe_unlock(p);
        long rc = oa_sleep_ms(1);
        if (rc == -OA_PIPE_EINTR) {
            return -OA_PIPE_EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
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
    if (len == 0) {
        return 0;
    }
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!p) {
        return -OA_PIPE_EBADF;
    }
    for (;;) {
        oa_pipe_lock(p);
        oa_pipe_prune_locked(p);
        if (!p->used || p->readers == 0) {
            oa_pipe_unlock(p);
            return -OA_PIPE_EPIPE;
        }
        if (p->count < OA_PIPE_BUF) {
            unsigned long space = OA_PIPE_BUF - p->count;
            unsigned long n = len < space ? len : space;
            const unsigned char *in = (const unsigned char *)buf;
            for (unsigned long i = 0; i < n; i++) {
                p->buf[p->tail] = in[i];
                p->tail = (p->tail + 1U) % OA_PIPE_BUF;
                p->count++;
            }
            oa_pipe_unlock(p);
            return (long)n;
        }
        if (entry->nonblock) {
            oa_pipe_unlock(p);
            return -OA_PIPE_EAGAIN;
        }
        oa_pipe_unlock(p);
        long rc = oa_sleep_ms(1);
        if (rc == -OA_PIPE_EINTR) {
            return -OA_PIPE_EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_pipe_close_impl(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -OA_PIPE_EBADF;
    }
    oa_pipe_t *p = oa_pipe_of(entry);
    entry->used = 0;
    if (!p) {
        return 0;
    }
    oa_pipe_lock(p);
    oa_pipe_prune_locked(p);
    oa_pipe_ref_sub_locked(p, (int)oa_getpid(), entry->write_end);
    if (entry->write_end) {
        if (p->writers > 0) {
            p->writers--;
        }
    } else if (p->readers > 0) {
        p->readers--;
    }
    if (p->readers == 0 && p->writers == 0) {
        __atomic_store_n(&p->lock, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&p->used, 0, __ATOMIC_RELEASE);
        return 0;
    }
    oa_pipe_unlock(p);
    return 0;
}

static int oa_pipe_poll_impl(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (!entry || !entry->used) {
        return -1;
    }
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!p) {
        return -1;
    }
    int events = 0;
    oa_pipe_lock(p);
    oa_pipe_prune_locked(p);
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
    oa_pipe_unlock(p);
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
    oa_pipe_t *p = oa_pipe_of(dst);
    if (p) {
        oa_pipe_lock(p);
        if (dst->write_end) {
            p->writers++;
        } else {
            p->readers++;
        }
        oa_pipe_ref_add_locked(p, (int)oa_getpid(), dst->write_end);
        oa_pipe_unlock(p);
    }
    int nfd = newfd < 0 ? oa_fd_alloc_virtual(&pipe_ops, dst)
                        : oa_fd_install_virtual(newfd, &pipe_ops, dst);
    if (nfd < 0) {
        if (p) {
            oa_pipe_lock(p);
            oa_pipe_ref_sub_locked(p, (int)oa_getpid(), dst->write_end);
            if (dst->write_end) {
                if (p->writers > 0) {
                    p->writers--;
                }
            } else if (p->readers > 0) {
                p->readers--;
            }
            oa_pipe_unlock(p);
        }
        dst->used = 0;
        return nfd;
    }
    return nfd;
}

static void oa_pipe_set_nonblock(oa_fd_t *f, int on) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    if (entry) {
        entry->nonblock = on ? 1 : 0;
    }
}

static void oa_pipe_fork_child(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!entry || !entry->used || !p) {
        return;
    }
    oa_pipe_lock(p);
    if (entry->write_end) {
        p->writers++;
    } else {
        p->readers++;
    }
    oa_pipe_unlock(p);
}

static void oa_pipe_fork_abort(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!entry || !entry->used || !p) {
        return;
    }
    oa_pipe_lock(p);
    if (entry->write_end) {
        if (p->writers > 0) {
            p->writers--;
        }
    } else if (p->readers > 0) {
        p->readers--;
    }
    oa_pipe_unlock(p);
}

static void oa_pipe_fork_child_post(oa_fd_t *f) {
    oa_pipe_fd_t *entry = oa_pipe_end(f);
    oa_pipe_t *p = oa_pipe_of(entry);
    if (!entry || !entry->used || !p) {
        return;
    }
    oa_pipe_lock(p);
    oa_pipe_ref_add_locked(p, (int)oa_getpid(), entry->write_end);
    oa_pipe_unlock(p);
}

static long oa_pipe_fsync(oa_fd_t *f) {
    (void)f;
    return -OA_PIPE_EINVAL;
}

static const oa_fd_ops_t pipe_ops = {
    .read = oa_pipe_read_impl,
    .write = oa_pipe_write_impl,
    .close = oa_pipe_close_impl,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_pipe_fstat_impl,
    .poll = oa_pipe_poll_impl,
    .fsync = oa_pipe_fsync,
    .dup = oa_pipe_dup_end,
    .set_nonblock = oa_pipe_set_nonblock,
    .fork_child = oa_pipe_fork_child,
    .fork_abort = oa_pipe_fork_abort,
    .fork_child_post = oa_pipe_fork_child_post,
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
    oa_pipe_shared_t *state = oa_pipe_state();
    oa_pipe_t *p = 0;
    int pipe_idx = -1;
    for (int i = 0; i < OA_PIPE_MAX; i++) {
        int expected = 0;
        if (__atomic_compare_exchange_n(&state->pipes[i].used, &expected, 1,
                                        0, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED)) {
            p = &state->pipes[i];
            pipe_idx = i;
            break;
        }
    }
    if (!p) {
        return -OA_PIPE_EMFILE;
    }
    __atomic_store_n(&p->lock, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&p->readers, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&p->writers, 1, __ATOMIC_RELAXED);
    for (int i = 0; i < OA_PIPE_PID_SLOTS; i++) {
        p->refs[i].pid = 0;
        p->refs[i].readers = 0;
        p->refs[i].writers = 0;
    }
    oa_pipe_ref_add_locked(p, (int)oa_getpid(), 0);
    oa_pipe_ref_add_locked(p, (int)oa_getpid(), 1);
    p->head = 0;
    p->tail = 0;
    p->count = 0;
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
        __atomic_store_n(&p->used, 0, __ATOMIC_RELEASE);
        return -OA_PIPE_EMFILE;
    }
    g_oa_pipe_fds[rend].used = 1;
    g_oa_pipe_fds[rend].pipe = pipe_idx;
    g_oa_pipe_fds[rend].write_end = 0;
    g_oa_pipe_fds[rend].nonblock = 0;
    g_oa_pipe_fds[wend].used = 1;
    g_oa_pipe_fds[wend].pipe = pipe_idx;
    g_oa_pipe_fds[wend].write_end = 1;
    g_oa_pipe_fds[wend].nonblock = 0;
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
        __atomic_store_n(&p->used, 0, __ATOMIC_RELEASE);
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
    oa_pipe_t *sp = oa_pipe_of(src);
    oa_pipe_t *dp = oa_pipe_of(dst);
    if (!sp || !dp) {
        return -OA_PIPE_EINVAL;
    }
    for (;;) {
        oa_pipe_lock(sp);
        oa_pipe_lock(dp);
        if (sp->count == 0) {
            if (sp->writers == 0) {
                oa_pipe_unlock(dp);
                oa_pipe_unlock(sp);
                return 0;
            }
            oa_pipe_unlock(dp);
            oa_pipe_unlock(sp);
            if (nonblock) {
                return -OA_PIPE_EAGAIN;
            }
            long rc = oa_sleep_ms(1);
            if (rc == -OA_PIPE_EINTR) {
                return -OA_PIPE_EINTR;
            }
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
            continue;
        }
        if (dp->readers == 0) {
            oa_pipe_unlock(dp);
            oa_pipe_unlock(sp);
            return -OA_PIPE_EPIPE;
        }
        unsigned long space = OA_PIPE_BUF - dp->count;
        if (space == 0) {
            oa_pipe_unlock(dp);
            oa_pipe_unlock(sp);
            if (nonblock) {
                return -OA_PIPE_EAGAIN;
            }
            long rc = oa_sleep_ms(1);
            if (rc == -OA_PIPE_EINTR) {
                return -OA_PIPE_EINTR;
            }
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
        oa_pipe_unlock(dp);
        oa_pipe_unlock(sp);
        return (long)n;
    }
}
