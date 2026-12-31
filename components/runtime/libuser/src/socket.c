/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Backend-independent AF_UNIX socket support.  The musl network objects
 * (socket, socketpair, getsockopt, sendmsg, ...) stay upstream; this file
 * only supplies the Linux socket syscall semantics on top of libuser's
 * unified virtual fd table.
 */

#include "libuser.h"
#include "libuser_fd.h"

#define OA_SOCK_AF_UNIX 1
#define OA_SOCK_STREAM 1
#define OA_SOCK_DGRAM 2
#define OA_SOCK_TYPE_MASK 0xF
#define OA_SOCK_NONBLOCK 0x800
#define OA_SOCK_CLOEXEC 0x80000

#define OA_SOCK_SOL_SOCKET 1
#define OA_SOCK_SO_TYPE 3
#define OA_SOCK_SO_ERROR 4
#define OA_SOCK_SO_SNDBUF 7
#define OA_SOCK_SO_RCVBUF 8
#define OA_SOCK_SO_ACCEPTCONN 30
#define OA_SOCK_SO_PROTOCOL 38
#define OA_SOCK_SO_DOMAIN 39

#define OA_SOCK_MSG_DONTWAIT 0x40

#define OA_SOCK_EBADF 9
#define OA_SOCK_EAGAIN 11
#define OA_SOCK_ENOMEM 12
#define OA_SOCK_EFAULT 14
#define OA_SOCK_EINVAL 22
#define OA_SOCK_EMFILE 24
#define OA_SOCK_EPIPE 32
#define OA_SOCK_ENOSYS 38
#define OA_SOCK_EMSGSIZE 90
#define OA_SOCK_ENOPROTOOPT 92
#define OA_SOCK_ENOTSOCK 88
#define OA_SOCK_EPROTONOSUPPORT 93
#define OA_SOCK_EOPNOTSUPP 95
#define OA_SOCK_EAFNOSUPPORT 97
#define OA_SOCK_ENOENT 2
#define OA_SOCK_EINTR 4

#define OA_SOCK_MAX_PAIRS 4
#define OA_SOCK_PID_SLOTS 8
#define OA_SOCK_MSG_MAX 64
#define OA_SOCK_RING 4096
#define OA_SOCK_SNDBUF 4096
#define OA_SOCK_FD_SLOTS 24

typedef struct {
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned int msg_head;
    unsigned int msg_tail;
    unsigned int msg_count;
    unsigned int msg_len[OA_SOCK_MSG_MAX];
    unsigned char buf[OA_SOCK_RING];
} oa_sock_queue_t;

typedef struct {
    int pid;
    int count;
} oa_sock_pid_ref_t;

typedef struct {
    volatile int lock;
    int used;
    int domain;
    int type;
    int protocol;
    int connected;
    int refs[2];
    int shut_rd[2];
    int shut_wr[2];
    oa_sock_pid_ref_t pref[2][OA_SOCK_PID_SLOTS];
    oa_sock_queue_t q[2];
} oa_sock_pair_t;

typedef struct {
    volatile int lock;
    oa_sock_pair_t pairs[OA_SOCK_MAX_PAIRS];
} oa_sock_state_t;

typedef struct {
    int used;
    int pair;
    int side;
    int nonblock;
} oa_sock_fd_t;

static oa_sock_fd_t g_oa_sock_fds[OA_SOCK_FD_SLOTS];
static oa_sock_state_t g_oa_sock_local;
static oa_sock_state_t *g_oa_sock_state;
static const oa_fd_ops_t oa_sock_ops;

static void oa_sock_zero(void *ptr, unsigned long len) {
    unsigned char *p = (unsigned char *)ptr;
    for (unsigned long i = 0; i < len; i++) {
        p[i] = 0;
    }
}

static void oa_sock_copy(void *dst, const void *src, unsigned long len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < len; i++) {
        d[i] = s[i];
    }
}

static void oa_sock_spin_lock(volatile int *lock) {
    int expected = 0;
    while (!__atomic_compare_exchange_n(lock, &expected, 1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
        expected = 0;
    }
}

static void oa_sock_spin_unlock(volatile int *lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

static oa_sock_state_t *oa_sock_state(void) {
    if (g_oa_sock_state) {
        return g_oa_sock_state;
    }
    long addr = oa_mmap_shared(-1, sizeof(oa_sock_state_t), 0,
                               OA_PROT_READ | OA_PROT_WRITE);
    if (addr > 0) {
        g_oa_sock_state = (oa_sock_state_t *)(unsigned long)addr;
    } else {
        oa_sock_zero(&g_oa_sock_local, sizeof(g_oa_sock_local));
        g_oa_sock_state = &g_oa_sock_local;
    }
    return g_oa_sock_state;
}

static oa_sock_queue_t *oa_sock_queue(oa_sock_pair_t *pair, int side) {
    return pair ? &pair->q[side & 1] : 0;
}

static void oa_sock_q_put(oa_sock_queue_t *q, const void *buf,
                          unsigned long len) {
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        q->buf[q->tail] = in[i];
        q->tail = (q->tail + 1U) % OA_SOCK_RING;
    }
    q->count += (unsigned int)len;
}

static void oa_sock_q_get(oa_sock_queue_t *q, void *buf, unsigned long len) {
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        out[i] = q->buf[q->head];
        q->head = (q->head + 1U) % OA_SOCK_RING;
    }
    q->count -= (unsigned int)len;
}

static void oa_sock_q_drop(oa_sock_queue_t *q, unsigned long len) {
    q->head = (q->head + (unsigned int)len) % OA_SOCK_RING;
    q->count -= (unsigned int)len;
}

static void oa_sock_pid_ref_add_locked(oa_sock_pair_t *pair, int side,
                                       int pid, int count) {
    if (!pair || pid <= 0 || count <= 0) {
        return;
    }
    oa_sock_pid_ref_t *slot = 0;
    for (int i = 0; i < OA_SOCK_PID_SLOTS; i++) {
        oa_sock_pid_ref_t *r = &pair->pref[side & 1][i];
        if (r->pid == pid) {
            r->count += count;
            return;
        }
        if (r->pid == 0 && !slot) {
            slot = r;
        }
    }
    if (slot) {
        slot->pid = pid;
        slot->count = count;
    }
}

static void oa_sock_pid_ref_sub_locked(oa_sock_pair_t *pair, int side,
                                       int pid, int count) {
    if (!pair || pid <= 0 || count <= 0) {
        return;
    }
    for (int i = 0; i < OA_SOCK_PID_SLOTS; i++) {
        oa_sock_pid_ref_t *r = &pair->pref[side & 1][i];
        if (r->pid != pid) {
            continue;
        }
        r->count -= count;
        if (r->count <= 0) {
            r->pid = 0;
            r->count = 0;
        }
        return;
    }
}

/* Caller holds state lock and pair lock. */
static void oa_sock_prune_pair_locked(oa_sock_pair_t *pair) {
    if (!pair || !pair->used) {
        return;
    }
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < OA_SOCK_PID_SLOTS; i++) {
            oa_sock_pid_ref_t *r = &pair->pref[side][i];
            if (r->pid <= 0) {
                continue;
            }
            if (oa_kill(r->pid, 0) != -3) {
                continue;
            }
            if (pair->refs[side] >= r->count) {
                pair->refs[side] -= r->count;
            } else {
                pair->refs[side] = 0;
            }
            r->pid = 0;
            r->count = 0;
        }
    }
    if (pair->refs[0] <= 0 && pair->refs[1] <= 0) {
        pair->refs[0] = 0;
        pair->refs[1] = 0;
        pair->used = 0;
    }
}

/* Caller holds state lock. */
static void oa_sock_prune_locked(oa_sock_state_t *state) {
    for (int i = 0; i < OA_SOCK_MAX_PAIRS; i++) {
        oa_sock_pair_t *pair = &state->pairs[i];
        if (!pair->used) {
            continue;
        }
        oa_sock_spin_lock(&pair->lock);
        oa_sock_prune_pair_locked(pair);
        oa_sock_spin_unlock(&pair->lock);
    }
}

/* Caller holds state lock. */
static int oa_sock_alloc_pair_locked(oa_sock_state_t *state) {
    oa_sock_prune_locked(state);
    for (int i = 0; i < OA_SOCK_MAX_PAIRS; i++) {
        if (!state->pairs[i].used) {
            oa_sock_zero(&state->pairs[i], sizeof(state->pairs[i]));
            state->pairs[i].used = 1;
            return i;
        }
    }
    return -OA_SOCK_EMFILE;
}

static oa_sock_fd_t *oa_sock_alloc_entry_locked(void) {
    for (int i = 0; i < OA_SOCK_FD_SLOTS; i++) {
        if (!g_oa_sock_fds[i].used) {
            oa_sock_zero(&g_oa_sock_fds[i], sizeof(g_oa_sock_fds[i]));
            g_oa_sock_fds[i].used = 1;
            return &g_oa_sock_fds[i];
        }
    }
    return 0;
}

static oa_sock_fd_t *oa_sock_entry_of(oa_fd_t *f) {
    if (!f || f->ops != &oa_sock_ops) {
        return 0;
    }
    return (oa_sock_fd_t *)f->priv;
}

static oa_sock_fd_t *oa_sock_entry_for_fd(int fd) {
    oa_fd_t *f = oa_fd_slot(fd);
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    return entry && entry->used ? entry : 0;
}

static oa_sock_pair_t *oa_sock_pair_of(oa_sock_state_t *state,
                                       oa_sock_fd_t *entry) {
    if (!state || !entry || entry->pair < 0 ||
        entry->pair >= OA_SOCK_MAX_PAIRS ||
        (entry->side != 0 && entry->side != 1)) {
        return 0;
    }
    return &state->pairs[entry->pair];
}

static void oa_sock_release_entry(oa_sock_fd_t *entry) {
    if (!entry || !entry->used) {
        return;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (pair) {
        oa_sock_spin_lock(&pair->lock);
        if (pair->used && pair->refs[entry->side] > 0) {
            pair->refs[entry->side]--;
            oa_sock_pid_ref_sub_locked(pair, entry->side,
                                       (int)oa_getpid(), 1);
            if (pair->refs[0] <= 0 && pair->refs[1] <= 0) {
                pair->refs[0] = 0;
                pair->refs[1] = 0;
                pair->used = 0;
            }
        }
        oa_sock_spin_unlock(&pair->lock);
    }
    entry->used = 0;
    oa_sock_spin_unlock(&state->lock);
}

static long oa_sock_send_entry(oa_sock_fd_t *entry,
                               oa_sock_state_t *state, const void *buf,
                               unsigned long len, int nonblock) {
    if (!entry || !entry->used) {
        return -OA_SOCK_EBADF;
    }
    if (!buf) {
        return -OA_SOCK_EFAULT;
    }
    if (len == 0) {
        return 0;
    }
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (!pair) {
        return -OA_SOCK_EBADF;
    }
    int side = entry->side;
    int peer = side ^ 1;
    for (;;) {
        oa_sock_spin_lock(&pair->lock);
        if (!pair->used || pair->refs[side] <= 0) {
            oa_sock_spin_unlock(&pair->lock);
            return -OA_SOCK_EBADF;
        }
        if (pair->shut_wr[side]) {
            oa_sock_spin_unlock(&pair->lock);
            return -OA_SOCK_EPIPE;
        }
        if (!pair->connected || pair->refs[peer] <= 0 ||
            pair->shut_rd[peer]) {
            oa_sock_spin_unlock(&pair->lock);
            return -OA_SOCK_EPIPE;
        }
        oa_sock_queue_t *q = oa_sock_queue(pair, peer);
        if (pair->type == OA_SOCK_STREAM) {
            if (q->count < OA_SOCK_RING) {
                unsigned long space = OA_SOCK_RING - q->count;
                unsigned long n = len < space ? len : space;
                oa_sock_q_put(q, buf, n);
                oa_sock_spin_unlock(&pair->lock);
                return (long)n;
            }
        } else {
            if (len > OA_SOCK_RING) {
                oa_sock_spin_unlock(&pair->lock);
                return -OA_SOCK_EMSGSIZE;
            }
            if (q->msg_count < OA_SOCK_MSG_MAX &&
                OA_SOCK_RING - q->count >= len) {
                oa_sock_q_put(q, buf, len);
                q->msg_len[q->msg_tail] = (unsigned int)len;
                q->msg_tail = (q->msg_tail + 1U) % OA_SOCK_MSG_MAX;
                q->msg_count++;
                oa_sock_spin_unlock(&pair->lock);
                return (long)len;
            }
        }
        oa_sock_spin_unlock(&pair->lock);
        if (nonblock) {
            return -OA_SOCK_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc == -OA_SOCK_EINTR) {
            return -OA_SOCK_EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_sock_recv_entry(oa_sock_fd_t *entry,
                               oa_sock_state_t *state, void *buf,
                               unsigned long len, int nonblock) {
    if (!entry || !entry->used) {
        return -OA_SOCK_EBADF;
    }
    if (!buf) {
        return -OA_SOCK_EFAULT;
    }
    if (len == 0) {
        return 0;
    }
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (!pair) {
        return -OA_SOCK_EBADF;
    }
    int side = entry->side;
    int peer = side ^ 1;
    for (;;) {
        oa_sock_spin_lock(&pair->lock);
        if (!pair->used || pair->refs[side] <= 0) {
            oa_sock_spin_unlock(&pair->lock);
            return -OA_SOCK_EBADF;
        }
        oa_sock_queue_t *q = oa_sock_queue(pair, side);
        if (pair->type == OA_SOCK_STREAM) {
            if (q->count > 0) {
                unsigned long n = len < q->count ? len : q->count;
                oa_sock_q_get(q, buf, n);
                oa_sock_spin_unlock(&pair->lock);
                return (long)n;
            }
        } else if (q->msg_count > 0) {
            unsigned int mlen = q->msg_len[q->msg_head];
            q->msg_head = (q->msg_head + 1U) % OA_SOCK_MSG_MAX;
            q->msg_count--;
            unsigned long n = len < mlen ? len : mlen;
            oa_sock_q_get(q, buf, n);
            if (mlen > n) {
                oa_sock_q_drop(q, mlen - n);
            }
            oa_sock_spin_unlock(&pair->lock);
            return (long)n;
        }
        int closed = pair->shut_rd[side] || !pair->connected ||
                     pair->refs[peer] <= 0 || pair->shut_wr[peer];
        if (closed) {
            oa_sock_spin_unlock(&pair->lock);
            return 0;
        }
        oa_sock_spin_unlock(&pair->lock);
        if (nonblock) {
            return -OA_SOCK_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc == -OA_SOCK_EINTR) {
            return -OA_SOCK_EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_sock_read_impl(oa_fd_t *f, void *buf, unsigned long len) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return -OA_SOCK_EBADF;
    }
    return oa_sock_recv_entry(entry, oa_sock_state(), buf, len,
                              entry->nonblock);
}

static long oa_sock_write_impl(oa_fd_t *f, const void *buf,
                               unsigned long len) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return -OA_SOCK_EBADF;
    }
    return oa_sock_send_entry(entry, oa_sock_state(), buf, len,
                              entry->nonblock);
}

static long oa_sock_close_impl(oa_fd_t *f) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return -OA_SOCK_EBADF;
    }
    oa_sock_release_entry(entry);
    return 0;
}

static int oa_sock_poll_impl(oa_fd_t *f) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return -1;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (!pair) {
        return -1;
    }
    int side = entry->side;
    int peer = side ^ 1;
    int events = 0;
    oa_sock_spin_lock(&pair->lock);
    if (!pair->used || pair->refs[side] <= 0) {
        oa_sock_spin_unlock(&pair->lock);
        return -1;
    }
    oa_sock_queue_t *q = oa_sock_queue(pair, side);
    int readable = pair->type == OA_SOCK_STREAM ? q->count > 0
                                                : q->msg_count > 0;
    if (readable) {
        events |= OA_POLLIN;
    }
    int peer_closed = !pair->connected || pair->refs[peer] <= 0 ||
                      pair->shut_wr[peer];
    if (pair->shut_rd[side] || peer_closed) {
        events |= OA_POLLIN | OA_POLLHUP;
    }
    oa_sock_queue_t *pq = oa_sock_queue(pair, peer);
    int writable = pair->type == OA_SOCK_STREAM
                       ? pq->count < OA_SOCK_RING
                       : (pq->msg_count < OA_SOCK_MSG_MAX &&
                          pq->count < OA_SOCK_RING);
    if (!pair->shut_wr[side] && !peer_closed && pair->shut_rd[peer] == 0 &&
        writable) {
        events |= OA_POLLOUT;
    } else {
        events |= OA_POLLERR;
    }
    oa_sock_spin_unlock(&pair->lock);
    return events;
}

static long oa_sock_lseek_impl(oa_fd_t *f, long offset, int whence) {
    return oa_fd_stub_lseek(f, offset, whence);
}

static long oa_sock_fstat_impl(oa_fd_t *f, oa_stat_t *st) {
    return oa_fd_stub_fstat(f, st);
}

static long oa_sock_fsync_impl(oa_fd_t *f) {
    return oa_fd_stub_fsync(f);
}

static long oa_sock_dup_impl(oa_fd_t *f, int newfd) {
    oa_sock_fd_t *src = oa_sock_entry_of(f);
    if (!src || !src->used) {
        return -OA_SOCK_EBADF;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    oa_sock_fd_t *dst = oa_sock_alloc_entry_locked();
    if (!dst) {
        oa_sock_spin_unlock(&state->lock);
        return -OA_SOCK_EMFILE;
    }
    *dst = *src;
    oa_sock_pair_t *pair = oa_sock_pair_of(state, src);
    if (!pair) {
        dst->used = 0;
        oa_sock_spin_unlock(&state->lock);
        return -OA_SOCK_EBADF;
    }
    oa_sock_spin_lock(&pair->lock);
    if (!pair->used || pair->refs[src->side] <= 0) {
        oa_sock_spin_unlock(&pair->lock);
        dst->used = 0;
        oa_sock_spin_unlock(&state->lock);
        return -OA_SOCK_EBADF;
    }
    pair->refs[src->side]++;
    oa_sock_pid_ref_add_locked(pair, src->side, (int)oa_getpid(), 1);
    oa_sock_spin_unlock(&pair->lock);
    oa_sock_spin_unlock(&state->lock);

    int nfd = newfd < 0 ? oa_fd_alloc_virtual(&oa_sock_ops, dst)
                        : oa_fd_install_virtual(newfd, &oa_sock_ops, dst);
    if (nfd < 0) {
        oa_sock_spin_lock(&state->lock);
        oa_sock_spin_lock(&pair->lock);
        if (pair->refs[src->side] > 0) {
            pair->refs[src->side]--;
            oa_sock_pid_ref_sub_locked(pair, src->side,
                                       (int)oa_getpid(), 1);
            if (pair->refs[0] <= 0 && pair->refs[1] <= 0) {
                pair->refs[0] = 0;
                pair->refs[1] = 0;
                pair->used = 0;
            }
        }
        oa_sock_spin_unlock(&pair->lock);
        oa_sock_spin_unlock(&state->lock);
        dst->used = 0;
        return nfd;
    }
    return nfd;
}

static void oa_sock_set_nonblock(oa_fd_t *f, int on) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (entry) {
        entry->nonblock = on ? 1 : 0;
    }
}

static void oa_sock_fork_child(oa_fd_t *f) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (pair) {
        oa_sock_spin_lock(&pair->lock);
        if (pair->used) {
            pair->refs[entry->side]++;
        }
        oa_sock_spin_unlock(&pair->lock);
    }
    oa_sock_spin_unlock(&state->lock);
}

static void oa_sock_fork_abort(oa_fd_t *f) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (pair) {
        oa_sock_spin_lock(&pair->lock);
        if (pair->used && pair->refs[entry->side] > 0) {
            pair->refs[entry->side]--;
            if (pair->refs[0] <= 0 && pair->refs[1] <= 0) {
                pair->refs[0] = 0;
                pair->refs[1] = 0;
                pair->used = 0;
            }
        }
        oa_sock_spin_unlock(&pair->lock);
    }
    oa_sock_spin_unlock(&state->lock);
}

static void oa_sock_fork_child_post(oa_fd_t *f) {
    oa_sock_fd_t *entry = oa_sock_entry_of(f);
    if (!entry || !entry->used) {
        return;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (pair) {
        oa_sock_spin_lock(&pair->lock);
        if (pair->used && pair->refs[entry->side] > 0) {
            oa_sock_pid_ref_add_locked(pair, entry->side,
                                       (int)oa_getpid(), 1);
        }
        oa_sock_spin_unlock(&pair->lock);
    }
    oa_sock_spin_unlock(&state->lock);
}

static int oa_sock_parse_type(int type, int *base, int *nonblock) {
    if (!base || !nonblock) {
        return -OA_SOCK_EINVAL;
    }
    int flags = type & ~OA_SOCK_TYPE_MASK;
    if (flags & ~(OA_SOCK_NONBLOCK | OA_SOCK_CLOEXEC)) {
        return -OA_SOCK_EINVAL;
    }
    int kind = type & OA_SOCK_TYPE_MASK;
    if (kind != OA_SOCK_STREAM && kind != OA_SOCK_DGRAM) {
        return -OA_SOCK_EPROTONOSUPPORT;
    }
    *base = kind;
    *nonblock = (flags & OA_SOCK_NONBLOCK) != 0;
    return 0;
}

long oa_socket(int domain, int type, int protocol) {
    if (domain != OA_SOCK_AF_UNIX) {
        if (oa_net_socket_provider && oa_net_socket_provider->open) {
            return oa_net_socket_provider->open(domain, type, protocol);
        }
        return -OA_SOCK_EAFNOSUPPORT;
    }
    if (protocol != 0) {
        return -OA_SOCK_EPROTONOSUPPORT;
    }
    int base = 0;
    int nonblock = 0;
    int rc = oa_sock_parse_type(type, &base, &nonblock);
    if (rc != 0) {
        return rc;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    int idx = oa_sock_alloc_pair_locked(state);
    if (idx < 0) {
        oa_sock_spin_unlock(&state->lock);
        return idx;
    }
    oa_sock_pair_t *pair = &state->pairs[idx];
    pair->domain = domain;
    pair->type = base;
    pair->protocol = protocol;
    pair->connected = 0;
    pair->refs[0] = 1;
    pair->refs[1] = 0;
    oa_sock_pid_ref_add_locked(pair, 0, (int)oa_getpid(), 1);
    oa_sock_fd_t *entry = oa_sock_alloc_entry_locked();
    if (!entry) {
        pair->used = 0;
        oa_sock_spin_unlock(&state->lock);
        return -OA_SOCK_EMFILE;
    }
    entry->pair = idx;
    entry->side = 0;
    entry->nonblock = nonblock;
    oa_sock_spin_unlock(&state->lock);

    int fd = oa_fd_alloc_virtual(&oa_sock_ops, entry);
    if (fd < 0) {
        oa_sock_release_entry(entry);
        return fd;
    }
    return fd;
}

long oa_socketpair(int domain, int type, int protocol, int fds[2]) {
    if (!fds) {
        return -OA_SOCK_EFAULT;
    }
    if (domain != OA_SOCK_AF_UNIX) {
        return -OA_SOCK_EAFNOSUPPORT;
    }
    if (protocol != 0) {
        return -OA_SOCK_EPROTONOSUPPORT;
    }
    int base = 0;
    int nonblock = 0;
    int rc = oa_sock_parse_type(type, &base, &nonblock);
    if (rc != 0) {
        return rc;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_spin_lock(&state->lock);
    int idx = oa_sock_alloc_pair_locked(state);
    if (idx < 0) {
        oa_sock_spin_unlock(&state->lock);
        return idx;
    }
    oa_sock_pair_t *pair = &state->pairs[idx];
    pair->domain = domain;
    pair->type = base;
    pair->protocol = protocol;
    pair->connected = 1;
    pair->refs[0] = 1;
    pair->refs[1] = 1;
    int pid = (int)oa_getpid();
    oa_sock_pid_ref_add_locked(pair, 0, pid, 1);
    oa_sock_pid_ref_add_locked(pair, 1, pid, 1);
    oa_sock_fd_t *e0 = oa_sock_alloc_entry_locked();
    oa_sock_fd_t *e1 = e0 ? oa_sock_alloc_entry_locked() : 0;
    if (!e0 || !e1) {
        if (e0) {
            e0->used = 0;
        }
        pair->used = 0;
        oa_sock_spin_unlock(&state->lock);
        return -OA_SOCK_EMFILE;
    }
    e0->pair = idx;
    e0->side = 0;
    e0->nonblock = nonblock;
    e1->pair = idx;
    e1->side = 1;
    e1->nonblock = nonblock;
    oa_sock_spin_unlock(&state->lock);

    int fd0 = oa_fd_alloc_virtual(&oa_sock_ops, e0);
    if (fd0 < 0) {
        e0->used = 0;
        e1->used = 0;
        oa_sock_spin_lock(&state->lock);
        oa_sock_spin_lock(&pair->lock);
        pair->refs[0] = 0;
        pair->refs[1] = 0;
        pair->used = 0;
        oa_sock_spin_unlock(&pair->lock);
        oa_sock_spin_unlock(&state->lock);
        return fd0;
    }
    int fd1 = oa_fd_alloc_virtual(&oa_sock_ops, e1);
    if (fd1 < 0) {
        (void)oa_close(fd0);
        oa_sock_release_entry(e1);
        return fd1;
    }
    fds[0] = fd0;
    fds[1] = fd1;
    return 0;
}

long oa_socket_getsockopt(int fd, int level, int optname, void *optval,
                          unsigned int *optlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->getsockopt) {
            return oa_net_socket_provider->getsockopt(
                fd, level, optname, optval, optlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    if (!optval || !optlen) {
        return -OA_SOCK_EFAULT;
    }
    if (*optlen < sizeof(int)) {
        return -OA_SOCK_EINVAL;
    }
    if (level != OA_SOCK_SOL_SOCKET) {
        return -OA_SOCK_ENOPROTOOPT;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (!pair) {
        return -OA_SOCK_EBADF;
    }
    int value = 0;
    oa_sock_spin_lock(&pair->lock);
    if (!pair->used) {
        oa_sock_spin_unlock(&pair->lock);
        return -OA_SOCK_EBADF;
    }
    switch (optname) {
    case OA_SOCK_SO_SNDBUF:
    case OA_SOCK_SO_RCVBUF:
        value = OA_SOCK_SNDBUF;
        break;
    case OA_SOCK_SO_TYPE:
        value = pair->type;
        break;
    case OA_SOCK_SO_ERROR:
        value = 0;
        break;
    case OA_SOCK_SO_DOMAIN:
        value = pair->domain;
        break;
    case OA_SOCK_SO_PROTOCOL:
        value = pair->protocol;
        break;
    case OA_SOCK_SO_ACCEPTCONN:
        value = 0;
        break;
    default:
        oa_sock_spin_unlock(&pair->lock);
        return -OA_SOCK_ENOPROTOOPT;
    }
    oa_sock_spin_unlock(&pair->lock);
    oa_sock_copy(optval, &value, sizeof(value));
    *optlen = (unsigned int)sizeof(int);
    return 0;
}

long oa_socket_setsockopt(int fd, int level, int optname,
                          const void *optval, unsigned int optlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->setsockopt) {
            return oa_net_socket_provider->setsockopt(
                fd, level, optname, optval, optlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    if (level != OA_SOCK_SOL_SOCKET) {
        return -OA_SOCK_ENOPROTOOPT;
    }
    if (optlen > 0 && !optval) {
        return -OA_SOCK_EFAULT;
    }
    (void)optname;
    return 0;
}

long oa_socket_shutdown(int fd, int how) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider && oa_net_socket_provider->shutdown) {
            return oa_net_socket_provider->shutdown(fd, how);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    if (how < 0 || how > 2) {
        return -OA_SOCK_EINVAL;
    }
    oa_sock_state_t *state = oa_sock_state();
    oa_sock_pair_t *pair = oa_sock_pair_of(state, entry);
    if (!pair) {
        return -OA_SOCK_EBADF;
    }
    oa_sock_spin_lock(&pair->lock);
    if (!pair->used) {
        oa_sock_spin_unlock(&pair->lock);
        return -OA_SOCK_EBADF;
    }
    if (how == 0 || how == 2) {
        pair->shut_rd[entry->side] = 1;
    }
    if (how == 1 || how == 2) {
        pair->shut_wr[entry->side] = 1;
    }
    oa_sock_spin_unlock(&pair->lock);
    return 0;
}

long oa_socket_connect(int fd, const void *addr, int addrlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider && oa_net_socket_provider->connect) {
            return oa_net_socket_provider->connect(fd, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    if (!addr || addrlen < 2) {
        return -OA_SOCK_EINVAL;
    }
    const unsigned char *raw = (const unsigned char *)addr;
    unsigned int family = (unsigned int)raw[0] |
                          ((unsigned int)raw[1] << 8);
    if (family != OA_SOCK_AF_UNIX) {
        return -OA_SOCK_EAFNOSUPPORT;
    }
    /* No AF_UNIX server endpoint exists in this minimal runtime.  Returning
     * ENOENT is the normal Linux result for an absent filesystem socket. */
    return -OA_SOCK_ENOENT;
}

long oa_socket_bind(int fd, const void *addr, int addrlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider && oa_net_socket_provider->bind) {
            return oa_net_socket_provider->bind(fd, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    (void)addr;
    (void)addrlen;
    return -OA_SOCK_EOPNOTSUPP;
}

long oa_socket_listen(int fd, int backlog) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider && oa_net_socket_provider->listen) {
            return oa_net_socket_provider->listen(fd, backlog);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    (void)backlog;
    return -OA_SOCK_EOPNOTSUPP;
}

long oa_socket_accept(int fd, void *addr, unsigned int *addrlen, int flags) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider && oa_net_socket_provider->accept) {
            return oa_net_socket_provider->accept(
                fd, addr, addrlen, flags);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    (void)addr;
    (void)addrlen;
    (void)flags;
    return -OA_SOCK_EOPNOTSUPP;
}

static long oa_sock_name(int fd, void *addr, unsigned int *addrlen) {
    if (!addr || !addrlen) {
        return -OA_SOCK_EFAULT;
    }
    if (*addrlen >= 2) {
        unsigned char raw[2];
        raw[0] = OA_SOCK_AF_UNIX;
        raw[1] = 0;
        oa_sock_copy(addr, raw, 2);
    }
    *addrlen = 2;
    return 0;
}

long oa_socket_getsockname(int fd, void *addr, unsigned int *addrlen) {
    if (!oa_sock_entry_for_fd(fd)) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->getsockname) {
            return oa_net_socket_provider->getsockname(fd, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    return oa_sock_name(fd, addr, addrlen);
}

long oa_socket_getpeername(int fd, void *addr, unsigned int *addrlen) {
    if (!oa_sock_entry_for_fd(fd)) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->getpeername) {
            return oa_net_socket_provider->getpeername(fd, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    return oa_sock_name(fd, addr, addrlen);
}

long oa_socket_sendto(int fd, const void *buf, unsigned long len,
                      int flags, const void *addr, int addrlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->sendto) {
            return oa_net_socket_provider->sendto(
                fd, buf, len, flags, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    (void)addr;
    (void)addrlen;
    int nonblock = entry->nonblock || (flags & OA_SOCK_MSG_DONTWAIT);
    return oa_sock_send_entry(entry, oa_sock_state(), buf, len, nonblock);
}

long oa_socket_recvfrom(int fd, void *buf, unsigned long len,
                        int flags, void *addr, unsigned int *addrlen) {
    oa_sock_fd_t *entry = oa_sock_entry_for_fd(fd);
    if (!entry) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops) {
            return -OA_SOCK_EBADF;
        }
        if (oa_net_socket_provider &&
            oa_net_socket_provider->recvfrom) {
            return oa_net_socket_provider->recvfrom(
                fd, buf, len, flags, addr, addrlen);
        }
        return -OA_SOCK_ENOTSOCK;
    }
    int nonblock = entry->nonblock || (flags & OA_SOCK_MSG_DONTWAIT);
    long rc = oa_sock_recv_entry(entry, oa_sock_state(), buf, len,
                                 nonblock);
    if (rc >= 0 && addr && addrlen) {
        if (*addrlen >= 2) {
            unsigned char raw[2];
            raw[0] = OA_SOCK_AF_UNIX;
            raw[1] = 0;
            oa_sock_copy(addr, raw, 2);
        }
        *addrlen = 2;
    }
    return rc;
}

static const oa_fd_ops_t oa_sock_ops = {
    .read = oa_sock_read_impl,
    .write = oa_sock_write_impl,
    .close = oa_sock_close_impl,
    .lseek = oa_sock_lseek_impl,
    .fstat = oa_sock_fstat_impl,
    .poll = oa_sock_poll_impl,
    .fsync = oa_sock_fsync_impl,
    .dup = oa_sock_dup_impl,
    .set_nonblock = oa_sock_set_nonblock,
    .fork_child = oa_sock_fork_child,
    .fork_abort = oa_sock_fork_abort,
    .fork_child_post = oa_sock_fork_child_post,
};
