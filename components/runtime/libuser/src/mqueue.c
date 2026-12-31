/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Backend-independent POSIX message queues.  Queue state lives in a
 * shared mapping backed by a hidden VFS file so independently forked
 * processes (even ones that first call mq_open after fork) share names,
 * messages and notification state.  Each process keeps a local virtual
 * fd table entry referencing the shared queue object.
 */

#include "libuser.h"
#include "libuser_fd.h"

#define OA_MQ_MAX_QUEUES 8
#define OA_MQ_MAX_MSGS 40
#define OA_MQ_SLOT_SIZE 128
#define OA_MQ_NAME_MAX 64
#define OA_MQ_LOCAL_FDS 16

#define OA_MQ_MAGIC 0x514d414fU
#define OA_MQ_STATE_PATH "/tmp/.oa_mq_state"
#define OA_MQ_O_CREAT 0100
#define OA_MQ_O_EXCL 0200
#define OA_MQ_O_NONBLOCK 04000

#define OA_MQ_EBADF 9
#define OA_MQ_EAGAIN 11
#define OA_MQ_ENOMEM 12
#define OA_MQ_EACCES 13
#define OA_MQ_EFAULT 14
#define OA_MQ_EBUSY 16
#define OA_MQ_EEXIST 17
#define OA_MQ_ENOENT 2
#define OA_MQ_EINTR 4
#define OA_MQ_EINVAL 22
#define OA_MQ_EMFILE 24
#define OA_MQ_ENAMETOOLONG 36
#define OA_MQ_ENOSPC 28
#define OA_MQ_EMSGSIZE 90
#define OA_MQ_ETIMEDOUT 110

typedef struct {
    unsigned long len;
    unsigned int prio;
    unsigned char data[OA_MQ_SLOT_SIZE];
} oa_mq_msg_t;

#define OA_MQ_REF_PIDS 8

typedef struct {
    int used;
    int unlinked;
    char name[OA_MQ_NAME_MAX];
    long maxmsg;
    long msgsize;
    int refs;
    int ref_pids[OA_MQ_REF_PIDS];
    int ref_counts[OA_MQ_REF_PIDS];
    int count;
    int notify_active;
    int notify_pid;
    int notify_sig;
    int recv_waiters;
    oa_mq_msg_t msgs[OA_MQ_MAX_MSGS];
} oa_mq_queue_t;

typedef struct {
    volatile int init_lock;
    volatile unsigned int magic;
    volatile int owner_pgid;
    volatile int lock;
    oa_mq_queue_t queues[OA_MQ_MAX_QUEUES];
} oa_mq_state_t;

typedef struct {
    int used;
    int qidx;
    int access;
    int nonblock;
} oa_mq_fd_t;

static oa_mq_fd_t g_oa_mq_fds[OA_MQ_LOCAL_FDS];
static oa_mq_state_t g_oa_mq_local;
static oa_mq_state_t *g_oa_mq_state;
static const oa_fd_ops_t mq_ops;

static void oa_mq_copy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

static void oa_mq_zero(void *dst, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    for (unsigned long i = 0; i < n; i++) {
        d[i] = 0;
    }
}

static int oa_mq_streq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static unsigned long oa_mq_strlen(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

static void oa_mq_spin_lock(volatile int *lock) {
    int expected = 0;
    while (!__atomic_compare_exchange_n(lock, &expected, 1, 0,
                                        __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED)) {
        expected = 0;
    }
}

static void oa_mq_spin_unlock(volatile int *lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

static void oa_mq_prune_state(oa_mq_state_t *state);

static oa_mq_state_t *oa_mq_state(void) {
    if (g_oa_mq_state) {
        oa_mq_prune_state(g_oa_mq_state);
        return g_oa_mq_state;
    }
    long fd = oa_open(OA_MQ_STATE_PATH, OA_O_CREAT | OA_O_RDWR, 0600);
    oa_mq_state_t *state = 0;
    if (fd >= 0) {
        oa_stat_t st;
        if (oa_fstat((int)fd, &st) == 0 &&
            st.size < sizeof(oa_mq_state_t)) {
            (void)oa_ftruncate((int)fd, sizeof(oa_mq_state_t));
        }
        long addr = oa_mmap_shared((int)fd, sizeof(oa_mq_state_t), 0,
                                   OA_PROT_READ | OA_PROT_WRITE);
        (void)oa_close((int)fd);
        if (addr > 0) {
            state = (oa_mq_state_t *)(unsigned long)addr;
        }
    }
    if (!state) {
        long addr = oa_mmap_shared(-1, sizeof(oa_mq_state_t), 0,
                                   OA_PROT_READ | OA_PROT_WRITE);
        if (addr > 0) {
            state = (oa_mq_state_t *)(unsigned long)addr;
        } else {
            oa_mq_zero(&g_oa_mq_local, sizeof(g_oa_mq_local));
            state = &g_oa_mq_local;
        }
    }
    if (__atomic_load_n(&state->magic, __ATOMIC_ACQUIRE) != OA_MQ_MAGIC) {
        oa_mq_spin_lock(&state->init_lock);
        if (__atomic_load_n(&state->magic, __ATOMIC_ACQUIRE) != OA_MQ_MAGIC) {
            unsigned long off = sizeof(state->init_lock);
            oa_mq_zero((unsigned char *)state + off,
                       sizeof(*state) - off);
            __atomic_store_n(&state->magic, OA_MQ_MAGIC, __ATOMIC_RELEASE);
        }
        oa_mq_spin_unlock(&state->init_lock);
    }
    g_oa_mq_state = state;
    oa_mq_prune_state(state);
    return state;
}

static void oa_mq_ref_record_locked(oa_mq_queue_t *q, int pid) {
    if (!q || pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_MQ_REF_PIDS; i++) {
        if (q->ref_pids[i] == pid) {
            q->ref_counts[i]++;
            return;
        }
        if (q->ref_pids[i] == 0) {
            q->ref_pids[i] = pid;
            q->ref_counts[i] = 1;
            return;
        }
    }
}

static void oa_mq_ref_unrecord_locked(oa_mq_queue_t *q, int pid) {
    if (!q || pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_MQ_REF_PIDS; i++) {
        if (q->ref_pids[i] != pid) {
            continue;
        }
        if (q->ref_counts[i] > 0) {
            q->ref_counts[i]--;
        }
        if (q->ref_counts[i] == 0) {
            q->ref_pids[i] = 0;
        }
        return;
    }
}

static void oa_mq_prune_queue_locked(oa_mq_queue_t *q) {
    if (!q || !q->used) {
        return;
    }
    for (int i = 0; i < OA_MQ_REF_PIDS; i++) {
        int pid = q->ref_pids[i];
        if (pid <= 0) {
            continue;
        }
        if (oa_kill(pid, 0) == -3) {
            q->refs -= q->ref_counts[i];
            if (q->refs < 0) {
                q->refs = 0;
            }
            q->ref_pids[i] = 0;
            q->ref_counts[i] = 0;
        }
    }
    if (q->unlinked && q->refs == 0) {
        oa_mq_zero(q, sizeof(*q));
    }
}

static void oa_mq_prune_state(oa_mq_state_t *state) {
    if (!state) {
        return;
    }
    oa_mq_spin_lock(&state->lock);
    for (int i = 0; i < OA_MQ_MAX_QUEUES; i++) {
        oa_mq_prune_queue_locked(&state->queues[i]);
    }
    oa_mq_spin_unlock(&state->lock);
}

static oa_mq_fd_t *oa_mq_fd(oa_fd_t *f) {
    return f ? (oa_mq_fd_t *)f->priv : 0;
}

static oa_mq_queue_t *oa_mq_queue_of(oa_mq_fd_t *fd) {
    if (!fd || !fd->used || fd->qidx < 0 ||
        fd->qidx >= OA_MQ_MAX_QUEUES) {
        return 0;
    }
    return &oa_mq_state()->queues[fd->qidx];
}

static int oa_mq_fd_valid(oa_fd_t *f) {
    oa_mq_fd_t *fd = oa_mq_fd(f);
    if (!fd || !fd->used) {
        return 0;
    }
    oa_mq_state_t *state = oa_mq_state();
    if (fd->qidx < 0 || fd->qidx >= OA_MQ_MAX_QUEUES) {
        return 0;
    }
    return state->queues[fd->qidx].used != 0;
}

static int oa_mq_timeout_deadline(const oa_timespec_t *at, long long *deadline) {
    if (!at) {
        *deadline = -1;
        return 0;
    }
    if (at->tv_nsec < 0 || at->tv_nsec >= 1000000000LL) {
        return -OA_MQ_EINVAL;
    }
    long long sec = at->tv_sec;
    if (sec > (0x7fffffffffffffffLL - 999LL) / 1000LL) {
        *deadline = 0x7fffffffffffffffLL;
        return 0;
    }
    if (sec < (-0x7fffffffffffffffLL + 999LL) / 1000LL) {
        *deadline = -0x7fffffffffffffffLL;
        return 0;
    }
    *deadline = sec * 1000LL + (at->tv_nsec + 999999LL) / 1000000LL;
    return 0;
}

static int oa_mq_deadline_passed(long long deadline) {
    if (deadline < 0) {
        return 0;
    }
    long long now = oa_clock_ms_for(0);
    return now >= deadline;
}

static void oa_mq_attr_copy(oa_mq_attr_t *out, const oa_mq_attr_t *in) {
    out->mq_flags = in->mq_flags;
    out->mq_maxmsg = in->mq_maxmsg;
    out->mq_msgsize = in->mq_msgsize;
    out->mq_curmsgs = in->mq_curmsgs;
    for (int i = 0; i < 4; i++) {
        out->__unused[i] = 0;
    }
}

static void oa_mq_fill_attr(oa_mq_queue_t *q, oa_mq_fd_t *fd,
                            oa_mq_attr_t *attr) {
    attr->mq_flags = fd->nonblock ? OA_MQ_O_NONBLOCK : 0;
    attr->mq_maxmsg = q->maxmsg;
    attr->mq_msgsize = q->msgsize;
    attr->mq_curmsgs = q->count;
    for (int i = 0; i < 4; i++) {
        attr->__unused[i] = 0;
    }
}

static void oa_mq_insert_msg(oa_mq_queue_t *q, const void *msg,
                             unsigned long len, unsigned int prio) {
    int pos = q->count;
    while (pos > 0 && q->msgs[pos - 1].prio < prio) {
        pos--;
    }
    for (int i = q->count; i > pos; i--) {
        q->msgs[i] = q->msgs[i - 1];
    }
    q->msgs[pos].len = len;
    q->msgs[pos].prio = prio;
    if (len) {
        oa_mq_copy(q->msgs[pos].data, msg, len);
    }
    q->count++;
}

long oa_mq_open(const char *name, int flags, int mode,
                const oa_mq_attr_t *attr) {
    (void)mode;
    if (!name) {
        return -OA_MQ_EFAULT;
    }
    unsigned long nlen = oa_mq_strlen(name);
    if (nlen == 0) {
        return -OA_MQ_EINVAL;
    }
    if (nlen >= OA_MQ_NAME_MAX) {
        return -OA_MQ_ENAMETOOLONG;
    }
    for (unsigned long i = 0; i < nlen; i++) {
        if (name[i] == '/') {
            return -OA_MQ_EINVAL;
        }
    }
    int access = flags & 3;
    if (access > 2) {
        return -OA_MQ_EINVAL;
    }
    int creat = (flags & OA_MQ_O_CREAT) != 0;
    int excl = (flags & OA_MQ_O_EXCL) != 0;
    int nonblock = (flags & OA_MQ_O_NONBLOCK) != 0;
    long maxmsg = 10;
    long msgsize = OA_MQ_SLOT_SIZE;
    if (creat && attr) {
        maxmsg = attr->mq_maxmsg;
        msgsize = attr->mq_msgsize;
        if (maxmsg <= 0 || maxmsg > OA_MQ_MAX_MSGS ||
            msgsize <= 0 || msgsize > OA_MQ_SLOT_SIZE) {
            return -OA_MQ_EINVAL;
        }
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    int qidx = -1;
    for (int i = 0; i < OA_MQ_MAX_QUEUES; i++) {
        if (state->queues[i].used && !state->queues[i].unlinked &&
            oa_mq_streq(state->queues[i].name, name)) {
            qidx = i;
            break;
        }
    }
    if (qidx >= 0) {
        if (creat && excl) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EEXIST;
        }
    } else {
        if (!creat) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_ENOENT;
        }
        for (int i = 0; i < OA_MQ_MAX_QUEUES; i++) {
            if (!state->queues[i].used) {
                qidx = i;
                break;
            }
        }
        if (qidx < 0) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EMFILE;
        }
        oa_mq_queue_t *q = &state->queues[qidx];
        oa_mq_zero(q, sizeof(*q));
        q->used = 1;
        for (unsigned long i = 0; i <= nlen; i++) {
            q->name[i] = name[i];
        }
        q->maxmsg = maxmsg;
        q->msgsize = msgsize;
    }
    oa_mq_queue_t *q = &state->queues[qidx];
    int fd_slot = -1;
    for (int i = 0; i < OA_MQ_LOCAL_FDS; i++) {
        if (!g_oa_mq_fds[i].used) {
            fd_slot = i;
            break;
        }
    }
    if (fd_slot < 0) {
        oa_mq_spin_unlock(&state->lock);
        return -OA_MQ_EMFILE;
    }
    int vfd = oa_fd_alloc_virtual(&mq_ops, &g_oa_mq_fds[fd_slot]);
    if (vfd < 0) {
        oa_mq_spin_unlock(&state->lock);
        return vfd;
    }
    g_oa_mq_fds[fd_slot].used = 1;
    g_oa_mq_fds[fd_slot].qidx = qidx;
    g_oa_mq_fds[fd_slot].access = access;
    g_oa_mq_fds[fd_slot].nonblock = nonblock;
    q->refs++;
    oa_mq_ref_record_locked(q, (int)oa_getpid());
    oa_mq_spin_unlock(&state->lock);
    return vfd;
}

long oa_mq_unlink(const char *name) {
    if (!name) {
        return -OA_MQ_EFAULT;
    }
    unsigned long nlen = oa_mq_strlen(name);
    if (nlen == 0) {
        return -OA_MQ_EINVAL;
    }
    if (nlen >= OA_MQ_NAME_MAX) {
        return -OA_MQ_ENAMETOOLONG;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    int found = -1;
    for (int i = 0; i < OA_MQ_MAX_QUEUES; i++) {
        if (state->queues[i].used && !state->queues[i].unlinked &&
            oa_mq_streq(state->queues[i].name, name)) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        oa_mq_spin_unlock(&state->lock);
        return -OA_MQ_ENOENT;
    }
    oa_mq_queue_t *q = &state->queues[found];
    q->unlinked = 1;
    q->notify_active = 0;
    q->notify_pid = 0;
    q->notify_sig = 0;
    if (q->refs == 0) {
        oa_mq_zero(q, sizeof(*q));
    }
    oa_mq_spin_unlock(&state->lock);
    return 0;
}

long oa_mq_timedsend(int fd, const void *msg, unsigned long len,
                     unsigned int prio, const oa_timespec_t *abs_timeout) {
    if (!msg && len) {
        return -OA_MQ_EFAULT;
    }
    long long deadline = -1;
    int trc = oa_mq_timeout_deadline(abs_timeout, &deadline);
    if (trc != 0) {
        return trc;
    }
    if (prio >= 32768U) {
        return -OA_MQ_EINVAL;
    }
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &mq_ops || !oa_mq_fd_valid(f)) {
        return -OA_MQ_EBADF;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (mfd->access == OA_O_RDONLY) {
        return -OA_MQ_EBADF;
    }
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -OA_MQ_EBADF;
    }
    if (len > (unsigned long)q->msgsize) {
        return -OA_MQ_EMSGSIZE;
    }
    oa_mq_state_t *state = oa_mq_state();
    for (;;) {
        int notify = 0;
        int notify_pid = 0;
        int notify_sig = 0;
        oa_mq_spin_lock(&state->lock);
        if (!q->used) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EBADF;
        }
        if (q->count < q->maxmsg) {
            int was_empty = q->count == 0;
            oa_mq_insert_msg(q, msg, len, prio);
            if (was_empty && q->notify_active && q->recv_waiters == 0) {
                notify = 1;
                notify_pid = q->notify_pid;
                notify_sig = q->notify_sig;
                q->notify_active = 0;
                q->notify_pid = 0;
                q->notify_sig = 0;
            }
            oa_mq_spin_unlock(&state->lock);
            if (notify && notify_pid > 0 && notify_sig > 0) {
                (void)oa_kill(notify_pid, notify_sig);
            }
            return 0;
        }
        if (mfd->nonblock) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EAGAIN;
        }
        if (oa_mq_deadline_passed(deadline)) {
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_ETIMEDOUT;
        }
        oa_mq_spin_unlock(&state->lock);
        long rc = oa_sleep_ms(1);
        if (rc == -OA_MQ_EINTR) {
            return -OA_MQ_EINTR;
        }
    }
}

long oa_mq_timedreceive(int fd, void *msg, unsigned long len,
                        unsigned int *prio,
                        const oa_timespec_t *abs_timeout) {
    if (!msg && len) {
        return -OA_MQ_EFAULT;
    }
    long long deadline = -1;
    int trc = oa_mq_timeout_deadline(abs_timeout, &deadline);
    if (trc != 0) {
        return trc;
    }
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &mq_ops || !oa_mq_fd_valid(f)) {
        return -OA_MQ_EBADF;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (mfd->access == OA_O_WRONLY) {
        return -OA_MQ_EBADF;
    }
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -OA_MQ_EBADF;
    }
    if (len < (unsigned long)q->msgsize) {
        return -OA_MQ_EMSGSIZE;
    }
    oa_mq_state_t *state = oa_mq_state();
    int waiting = 0;
    for (;;) {
        oa_mq_spin_lock(&state->lock);
        if (!q->used) {
            if (waiting) {
                q->recv_waiters--;
            }
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EBADF;
        }
        if (q->count > 0) {
            if (waiting) {
                q->recv_waiters--;
                waiting = 0;
            }
            unsigned long mlen = q->msgs[0].len;
            unsigned int mprio = q->msgs[0].prio;
            if (mlen) {
                oa_mq_copy(msg, q->msgs[0].data, mlen);
            }
            if (prio) {
                *prio = mprio;
            }
            for (int i = 1; i < q->count; i++) {
                q->msgs[i - 1] = q->msgs[i];
            }
            q->count--;
            oa_mq_spin_unlock(&state->lock);
            return (long)mlen;
        }
        if (mfd->nonblock) {
            if (waiting) {
                q->recv_waiters--;
                waiting = 0;
            }
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EAGAIN;
        }
        if (oa_mq_deadline_passed(deadline)) {
            if (waiting) {
                q->recv_waiters--;
                waiting = 0;
            }
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_ETIMEDOUT;
        }
        if (!waiting) {
            q->recv_waiters++;
            waiting = 1;
        }
        oa_mq_spin_unlock(&state->lock);
        long rc = oa_sleep_ms(1);
        if (rc == -OA_MQ_EINTR) {
            oa_mq_spin_lock(&state->lock);
            if (waiting) {
                q->recv_waiters--;
                waiting = 0;
            }
            oa_mq_spin_unlock(&state->lock);
            return -OA_MQ_EINTR;
        }
    }
}

long oa_mq_getattr(int fd, oa_mq_attr_t *attr) {
    if (!attr) {
        return -OA_MQ_EFAULT;
    }
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &mq_ops || !oa_mq_fd_valid(f)) {
        return -OA_MQ_EBADF;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -OA_MQ_EBADF;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    oa_mq_fill_attr(q, mfd, attr);
    oa_mq_spin_unlock(&state->lock);
    return 0;
}

long oa_mq_setattr(int fd, const oa_mq_attr_t *newattr,
                   oa_mq_attr_t *oldattr) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &mq_ops || !oa_mq_fd_valid(f)) {
        return -OA_MQ_EBADF;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -OA_MQ_EBADF;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    if (oldattr) {
        oa_mq_fill_attr(q, mfd, oldattr);
    }
    if (newattr) {
        mfd->nonblock = (newattr->mq_flags & OA_MQ_O_NONBLOCK) != 0;
    }
    oa_mq_spin_unlock(&state->lock);
    return 0;
}

long oa_mq_notify(int fd, const oa_mq_notify_t *sev) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &mq_ops || !oa_mq_fd_valid(f)) {
        return -OA_MQ_EBADF;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -OA_MQ_EBADF;
    }
    if (sev && sev->notify != 0) {
        if (sev->notify == 1) {
            return 0;
        }
        return -OA_MQ_EINVAL;
    }
    int pid = (int)oa_getpid();
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    if (!q->used) {
        oa_mq_spin_unlock(&state->lock);
        return -OA_MQ_EBADF;
    }
    if (!sev) {
        if (q->notify_active && q->notify_pid == pid) {
            q->notify_active = 0;
            q->notify_pid = 0;
            q->notify_sig = 0;
        }
        oa_mq_spin_unlock(&state->lock);
        return 0;
    }
    if (q->notify_active) {
        oa_mq_spin_unlock(&state->lock);
        return -OA_MQ_EBUSY;
    }
    q->notify_active = 1;
    q->notify_pid = pid;
    q->notify_sig = sev->signo;
    oa_mq_spin_unlock(&state->lock);
    return 0;
}

static long oa_mq_read(oa_fd_t *f, void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_MQ_EBADF;
}

static long oa_mq_write(oa_fd_t *f, const void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_MQ_EBADF;
}

static long oa_mq_close_impl(oa_fd_t *f) {
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (!mfd || !mfd->used) {
        return -OA_MQ_EBADF;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    int qidx = mfd->qidx;
    mfd->used = 0;
    if (qidx >= 0 && qidx < OA_MQ_MAX_QUEUES) {
        oa_mq_queue_t *q = &state->queues[qidx];
        if (q->used && q->refs > 0) {
            q->refs--;
        }
        if (q->used) {
            oa_mq_ref_unrecord_locked(q, (int)oa_getpid());
        }
        if (q->used) {
            oa_mq_prune_queue_locked(q);
        }
    }
    oa_mq_spin_unlock(&state->lock);
    return 0;
}

static long oa_mq_lseek(oa_fd_t *f, long offset, int whence) {
    (void)f;
    (void)offset;
    (void)whence;
    return -29;
}

static long oa_mq_fstat(oa_fd_t *f, oa_stat_t *st) {
    (void)f;
    if (!st) {
        return -14;
    }
    oa_mq_zero(st, sizeof(*st));
    st->type = 4;
    st->mode = 0600U;
    return 0;
}

static int oa_mq_poll(oa_fd_t *f) {
    if (!f || !oa_mq_fd_valid(f)) {
        return -1;
    }
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    oa_mq_queue_t *q = oa_mq_queue_of(mfd);
    if (!q) {
        return -1;
    }
    oa_mq_state_t *state = oa_mq_state();
    int events = 0;
    oa_mq_spin_lock(&state->lock);
    if (mfd->access != OA_O_WRONLY && q->count > 0) {
        events |= OA_POLLIN;
    }
    if (mfd->access != OA_O_RDONLY && q->count < q->maxmsg) {
        events |= OA_POLLOUT;
    }
    oa_mq_spin_unlock(&state->lock);
    return events;
}

static long oa_mq_fsync(oa_fd_t *f) {
    (void)f;
    return 0;
}

static long oa_mq_dup_impl(oa_fd_t *f, int newfd) {
    oa_mq_fd_t *src = oa_mq_fd(f);
    if (!src || !src->used) {
        return -OA_MQ_EBADF;
    }
    int slot = -1;
    for (int i = 0; i < OA_MQ_LOCAL_FDS; i++) {
        if (!g_oa_mq_fds[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -OA_MQ_EMFILE;
    }
    g_oa_mq_fds[slot] = *src;
    int nfd = newfd < 0
                  ? oa_fd_alloc_virtual(&mq_ops, &g_oa_mq_fds[slot])
                  : oa_fd_install_virtual(newfd, &mq_ops,
                                          &g_oa_mq_fds[slot]);
    if (nfd < 0) {
        g_oa_mq_fds[slot].used = 0;
        return nfd;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    state->queues[src->qidx].refs++;
    oa_mq_ref_record_locked(&state->queues[src->qidx], (int)oa_getpid());
    oa_mq_spin_unlock(&state->lock);
    return nfd;
}

static void oa_mq_set_nonblock(oa_fd_t *f, int on) {
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (mfd) {
        mfd->nonblock = on ? 1 : 0;
    }
}

static void oa_mq_fork_child(oa_fd_t *f) {
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (!mfd || !mfd->used) {
        return;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    if (mfd->qidx >= 0 && mfd->qidx < OA_MQ_MAX_QUEUES &&
        state->queues[mfd->qidx].used) {
        state->queues[mfd->qidx].refs++;
    }
    oa_mq_spin_unlock(&state->lock);
}

static void oa_mq_fork_child_post(oa_fd_t *f) {
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (!mfd || !mfd->used) {
        return;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    if (mfd->qidx >= 0 && mfd->qidx < OA_MQ_MAX_QUEUES &&
        state->queues[mfd->qidx].used) {
        oa_mq_ref_record_locked(&state->queues[mfd->qidx],
                                (int)oa_getpid());
    }
    oa_mq_spin_unlock(&state->lock);
}

static void oa_mq_fork_abort(oa_fd_t *f) {
    oa_mq_fd_t *mfd = oa_mq_fd(f);
    if (!mfd || !mfd->used) {
        return;
    }
    oa_mq_state_t *state = oa_mq_state();
    oa_mq_spin_lock(&state->lock);
    if (mfd->qidx >= 0 && mfd->qidx < OA_MQ_MAX_QUEUES &&
        state->queues[mfd->qidx].used) {
        oa_mq_queue_t *q = &state->queues[mfd->qidx];
        if (q->refs > 0) {
            q->refs--;
        }
    }
    oa_mq_spin_unlock(&state->lock);
}

static const oa_fd_ops_t mq_ops = {
    .read = oa_mq_read,
    .write = oa_mq_write,
    .close = oa_mq_close_impl,
    .lseek = oa_mq_lseek,
    .fstat = oa_mq_fstat,
    .poll = oa_mq_poll,
    .fsync = oa_mq_fsync,
    .dup = oa_mq_dup_impl,
    .set_nonblock = oa_mq_set_nonblock,
    .fork_child = oa_mq_fork_child,
    .fork_abort = oa_mq_fork_abort,
    .fork_child_post = oa_mq_fork_child_post,
};
