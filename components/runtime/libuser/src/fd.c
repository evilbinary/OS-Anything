/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Unified descriptor table and anonymous descriptors (eventfd, timerfd,
 * pidfd).  Every fd has an oa_fd_ops_t table bound at creation, so each
 * operation is one indirect call without type branches.
 */

#include "libuser.h"
#include "libuser_fd.h"

#define OA_FD_EBADF 9
#define OA_FD_ENOMEM 12
#define OA_FD_EAGAIN 11
#define OA_FD_ENODEV 19
#define OA_FD_EINVAL 22
#define OA_FD_EMFILE 24
#define OA_FD_ENOTTY 25
#define OA_FD_ENOSPC 28
#define OA_FD_ESPIPE 29
#define OA_FD_EFAULT 14
#define OA_FD_EEXIST 17
#define OA_FD_EPERM 1
#define OA_FD_ENOTSUP 95

#define OA_EVENTFD_SEMAPHORE 1
#define OA_TFD_TIMER_ABSTIME 1
#define OA_TFD_TIMER_CANCEL_ON_SET 2
#define OA_O_NONBLOCK 0x800
#define OA_O_CLOEXEC 0x80000

#define OA_EVENTFD_MAX 8
#define OA_TIMERFD_MAX 8
#define OA_PIDFD_MAX 8

typedef struct {
    int refs;
    unsigned char refs_pad[4];
    int nonblock;
    int semaphore;
    unsigned long long value;
} oa_eventfd_t;

typedef struct {
    int refs;
    int nonblock;
    int clockid;
    int armed;
    unsigned long long ticks;
    long long next_ms;
    long long interval_ms;
} oa_timerfd_t;

typedef struct {
    int refs;
    int nonblock;
    int pid;
} oa_pidfd_t;

static oa_eventfd_t g_eventfds[OA_EVENTFD_MAX];
static oa_timerfd_t g_timerfds[OA_TIMERFD_MAX];
static oa_pidfd_t g_pidfds[OA_PIDFD_MAX];
static oa_fd_t g_fds[OA_FD_MAX];
static int g_fds_ready;

static void oa_zero(void *ptr, unsigned long len) {
    unsigned char *p = (unsigned char *)ptr;
    for (unsigned long i = 0; i < len; i++) {
        p[i] = 0;
    }
}

static void oa_copy(void *dst, const void *src, unsigned long len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < len; i++) {
        d[i] = s[i];
    }
}

static void oa_fd_init_table(void) {
    if (g_fds_ready) {
        return;
    }
    g_fds_ready = 1;
    for (int i = 0; i < OA_FD_MAX; i++) {
        g_fds[i].ops = i < OA_FD_BACKEND_MAX ? &oa_backend_fd_ops : 0;
        g_fds[i].priv = 0;
        g_fds[i].fd = i;
        g_fds[i].reserved = 0;
    }
}

oa_fd_t *oa_fd_slot(int fd) {
    if (fd < 0 || fd >= OA_FD_MAX) {
        return 0;
    }
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    return &g_fds[fd];
}

void oa_fd_bind_native(int fd) {
    if (fd < 0 || fd >= OA_FD_MAX) {
        return;
    }
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    if (fd < OA_FD_BACKEND_MAX || !g_fds[fd].ops) {
        g_fds[fd].ops = &oa_backend_fd_ops;
        g_fds[fd].priv = 0;
        g_fds[fd].fd = fd;
    }
}

int oa_fd_alloc_virtual(const oa_fd_ops_t *ops, void *priv) {
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    if (!ops) {
        return -OA_FD_EINVAL;
    }
    for (int i = OA_FD_BACKEND_MAX; i < OA_FD_MAX; i++) {
        if (!g_fds[i].ops) {
            g_fds[i].ops = ops;
            g_fds[i].priv = priv;
            g_fds[i].fd = i;
            return i;
        }
    }
    return -OA_FD_EMFILE;
}

static long oa_fd_close_slot(int fd) {
    oa_fd_t *f = &g_fds[fd];
    if (!f->ops) {
        return -OA_FD_EBADF;
    }
    long rc = f->ops->close(f);
    oa_mmap_forget_fd(fd);
    if (fd >= OA_FD_BACKEND_MAX) {
        f->ops = 0;
        f->priv = 0;
    }
    return rc;
}

int oa_fd_install_virtual(int fd, const oa_fd_ops_t *ops, void *priv) {
    if (fd < OA_FD_BACKEND_MAX || fd >= OA_FD_MAX || !ops) {
        return -OA_FD_EINVAL;
    }
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    if (g_fds[fd].ops) {
        (void)oa_fd_close_slot(fd);
    }
    g_fds[fd].ops = ops;
    g_fds[fd].priv = priv;
    g_fds[fd].fd = fd;
    return fd;
}

long oa_fd_dup_shared(oa_fd_t *f, int newfd, const oa_fd_ops_t *ops,
                      int *refs) {
    if (!f || !ops || !refs) {
        return -OA_FD_EINVAL;
    }
    int nfd = newfd < 0 ? oa_fd_alloc_virtual(ops, f->priv)
                        : oa_fd_install_virtual(newfd, ops, f->priv);
    if (nfd < 0) {
        return nfd;
    }
    (*refs)++;
    return nfd;
}

void oa_virtual_fds_fork(void) {
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    for (int i = OA_FD_BACKEND_MAX; i < OA_FD_MAX; i++) {
        oa_fd_t *f = &g_fds[i];
        if (f->ops && f->ops != &oa_backend_fd_ops &&
            f->ops->fork_child) {
            f->ops->fork_child(f);
        }
    }
}

void oa_virtual_fds_fork_abort(void) {
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    for (int i = OA_FD_BACKEND_MAX; i < OA_FD_MAX; i++) {
        oa_fd_t *f = &g_fds[i];
        if (f->ops && f->ops != &oa_backend_fd_ops &&
            f->ops->fork_abort) {
            f->ops->fork_abort(f);
        }
    }
}

void oa_virtual_fds_fork_child_post(void) {
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    for (int i = OA_FD_BACKEND_MAX; i < OA_FD_MAX; i++) {
        oa_fd_t *f = &g_fds[i];
        if (f->ops && f->ops != &oa_backend_fd_ops &&
            f->ops->fork_child_post) {
            f->ops->fork_child_post(f);
        }
    }
}

void oa_virtual_fds_close_all(void) {
    if (!g_fds_ready) {
        oa_fd_init_table();
    }
    for (int i = OA_FD_BACKEND_MAX; i < OA_FD_MAX; i++) {
        oa_fd_t *f = &g_fds[i];
        if (!f->ops || f->ops == &oa_backend_fd_ops) {
            continue;
        }
        if (f->ops->close) {
            (void)f->ops->close(f);
        }
        oa_mmap_forget_fd(i);
        f->ops = 0;
        f->priv = 0;
    }
}

long oa_fd_stub_lseek(oa_fd_t *f, long offset, int whence) {
    (void)f;
    (void)offset;
    (void)whence;
    return -OA_FD_ESPIPE;
}

long oa_fd_stub_fstat(oa_fd_t *f, oa_stat_t *st) {
    (void)f;
    if (!st) {
        return -OA_FD_EFAULT;
    }
    oa_zero(st, sizeof(*st));
    st->type = 5;
    st->mode = 0600U;
    st->size = 0;
    return 0;
}

long oa_fd_stub_fsync(oa_fd_t *f) {
    (void)f;
    return 0;
}

/* ---- user-space device descriptors ------------------------------------ */

#define OA_FD_DEVICE_MAX 8
#define OA_FD_DEVICE_PREFIX_MAX 48

typedef struct {
    int used;
    char prefix[OA_FD_DEVICE_PREFIX_MAX];
    const oa_fd_device_ops_t *ops;
} oa_fd_device_class_t;

typedef struct {
    int used;
    int refs;
    const oa_fd_device_ops_t *ops;
    void *handle;
} oa_fd_device_inst_t;

typedef struct {
    oa_fd_device_inst_t *inst;
} oa_fd_device_priv_t;

static oa_fd_device_class_t g_device_classes[OA_FD_DEVICE_MAX];
static oa_fd_device_inst_t g_device_insts[OA_FD_MAX];
static oa_fd_device_priv_t g_device_privs[OA_FD_MAX];
static const oa_fd_ops_t g_device_fd_ops;

static int oa_device_path_prefix(const char *path, const char *prefix) {
    unsigned long i = 0;
    while (prefix[i]) {
        if (!path[i] || path[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int oa_device_text_equal(const char *a, const char *b) {
    unsigned long i = 0;
    while (a[i] && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

int oa_fd_device_register(const char *path_prefix,
                          const oa_fd_device_ops_t *ops) {
    if (!path_prefix || !path_prefix[0] || !ops || !ops->open) {
        return -OA_FD_EINVAL;
    }
    unsigned long len = 0;
    while (path_prefix[len]) {
        len++;
    }
    if (len >= OA_FD_DEVICE_PREFIX_MAX) {
        return -OA_FD_EINVAL;
    }
    for (int i = 0; i < OA_FD_DEVICE_MAX; i++) {
        if (!g_device_classes[i].used) {
            continue;
        }
        if (oa_device_text_equal(g_device_classes[i].prefix, path_prefix)) {
            return g_device_classes[i].ops == ops ? 0 : -OA_FD_EEXIST;
        }
    }
    int slot = -1;
    for (int i = 0; i < OA_FD_DEVICE_MAX; i++) {
        if (!g_device_classes[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -OA_FD_ENOSPC;
    }
    for (unsigned long i = 0; i <= len; i++) {
        g_device_classes[slot].prefix[i] = path_prefix[i];
    }
    g_device_classes[slot].ops = ops;
    g_device_classes[slot].used = 1;
    return 0;
}

static oa_fd_device_inst_t *oa_device_inst_alloc(
    const oa_fd_device_ops_t *ops, void *handle) {
    for (int i = 0; i < OA_FD_MAX; i++) {
        if (g_device_insts[i].used) {
            continue;
        }
        oa_fd_device_inst_t *inst = &g_device_insts[i];
        inst->used = 1;
        inst->refs = 1;
        inst->ops = ops;
        inst->handle = handle;
        return inst;
    }
    return 0;
}

static void oa_device_inst_release(oa_fd_device_inst_t *inst) {
    if (!inst || !inst->used) {
        return;
    }
    if (inst->refs > 1) {
        inst->refs--;
        return;
    }
    if (inst->ops && inst->ops->close) {
        inst->ops->close(inst->handle);
    }
    inst->used = 0;
    inst->refs = 0;
    inst->ops = 0;
    inst->handle = 0;
}

static int oa_fd_device_open_path(const char *path, int flags,
                                  long *out_fd) {
    if (!path || !out_fd) {
        return 0;
    }
    int best = -1;
    unsigned long best_len = 0;
    for (int i = 0; i < OA_FD_DEVICE_MAX; i++) {
        if (!g_device_classes[i].used ||
            !g_device_classes[i].ops ||
            !oa_device_path_prefix(path, g_device_classes[i].prefix)) {
            continue;
        }
        unsigned long len = 0;
        while (g_device_classes[i].prefix[len]) {
            len++;
        }
        if (best < 0 || len > best_len) {
            best = i;
            best_len = len;
        }
    }
    if (best < 0) {
        return 0;
    }
    const oa_fd_device_ops_t *ops = g_device_classes[best].ops;
    void *handle = 0;
    int rc = ops->open(path, flags, &handle);
    if (rc < 0 || !handle) {
        *out_fd = rc < 0 ? rc : -OA_FD_ENODEV;
        return 1;
    }
    oa_fd_device_inst_t *inst = oa_device_inst_alloc(ops, handle);
    if (!inst) {
        if (ops->close) {
            ops->close(handle);
        }
        *out_fd = -OA_FD_EMFILE;
        return 1;
    }
    int fd = oa_fd_alloc_virtual(&g_device_fd_ops, 0);
    if (fd < 0) {
        oa_device_inst_release(inst);
        *out_fd = fd;
        return 1;
    }
    g_device_privs[fd].inst = inst;
    g_fds[fd].priv = &g_device_privs[fd];
    *out_fd = fd;
    return 1;
}

static oa_fd_device_priv_t *oa_device_priv(oa_fd_t *f) {
    if (!f || !f->priv) {
        return 0;
    }
    return (oa_fd_device_priv_t *)f->priv;
}

static long oa_device_read(oa_fd_t *f, void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_device_write(oa_fd_t *f, const void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_device_ioctl(oa_fd_t *f, unsigned long request, void *arg) {
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (!dev || !dev->inst || !dev->inst->ops ||
        !dev->inst->ops->ioctl) {
        return -OA_FD_ENOTTY;
    }
    return dev->inst->ops->ioctl(dev->inst->handle, request, arg);
}

static long oa_device_mmap(oa_fd_t *f, unsigned long len, int prot,
                           int flags, long long off) {
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (!dev || !dev->inst || !dev->inst->ops ||
        !dev->inst->ops->mmap) {
        return -OA_FD_ENOTSUP;
    }
    if (len == 0 || off < 0) {
        return -OA_FD_EINVAL;
    }
    return dev->inst->ops->mmap(dev->inst->handle, len, prot, flags, off);
}

static long oa_device_munmap(oa_fd_t *f, void *addr, unsigned long len) {
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (!dev || !dev->inst || !dev->inst->ops ||
        !dev->inst->ops->munmap) {
        return 0;
    }
    return dev->inst->ops->munmap(dev->inst->handle, addr, len);
}

static long oa_device_close(oa_fd_t *f) {
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (dev && dev->inst) {
        oa_device_inst_release(dev->inst);
        dev->inst = 0;
    }
    return 0;
}

static int oa_device_poll(oa_fd_t *f) {
    (void)f;
    return OA_POLLOUT;
}

static long oa_device_dup(oa_fd_t *f, int newfd) {
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (!dev || !dev->inst) {
        return -OA_FD_EBADF;
    }
    int nfd = newfd < 0 ? oa_fd_alloc_virtual(&g_device_fd_ops, 0)
                        : oa_fd_install_virtual(newfd, &g_device_fd_ops, 0);
    if (nfd < 0) {
        return nfd;
    }
    g_device_privs[nfd].inst = dev->inst;
    g_fds[nfd].priv = &g_device_privs[nfd];
    dev->inst->refs++;
    return nfd;
}

static const oa_fd_ops_t g_device_fd_ops = {
    .read = oa_device_read,
    .write = oa_device_write,
    .close = oa_device_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .ioctl = oa_device_ioctl,
    .mmap = oa_device_mmap,
    .munmap = oa_device_munmap,
    .poll = oa_device_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_device_dup,
    .set_nonblock = 0,
};

void *oa_fd_device_handle(int fd, const oa_fd_device_ops_t *ops) {
    if (!ops) {
        return 0;
    }
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || !f->ops || f->ops != &g_device_fd_ops) {
        return 0;
    }
    oa_fd_device_priv_t *dev = oa_device_priv(f);
    if (!dev || !dev->inst || dev->inst->ops != ops) {
        return 0;
    }
    return dev->inst->handle;
}

static const oa_fd_ops_t g_eventfd_ops;
static const oa_fd_ops_t g_timerfd_ops;
static const oa_fd_ops_t g_pidfd_ops;

/* ---- shared timer helpers ---------------------------------------------- */

static long long oa_timer_clock_ms(int clockid) {
    return oa_clock_ms_for(clockid);
}

static long long oa_timer_timespec_ms(long long sec, long long nsec) {
    return sec * 1000LL + (nsec + 999999LL) / 1000000LL;
}

static void oa_timer_expire(oa_timerfd_t *t, long long now) {
    if (!t->armed || now < t->next_ms) {
        return;
    }
    if (t->interval_ms > 0) {
        long long delta = now - t->next_ms;
        long long n = delta / t->interval_ms + 1;
        t->ticks += (unsigned long long)n;
        t->next_ms += n * t->interval_ms;
    } else {
        t->ticks++;
        t->armed = 0;
    }
}

void oa_fd_poll_update(void) {
    for (int i = 0; i < OA_TIMERFD_MAX; i++) {
        oa_timerfd_t *t = &g_timerfds[i];
        if (t->refs > 0) {
            oa_timer_expire(t, oa_timer_clock_ms(t->clockid));
        }
    }
}

/* ---- eventfd ----------------------------------------------------------- */

static long oa_eventfd_read(oa_fd_t *f, void *buf, unsigned long len) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    if (!buf) {
        return -OA_FD_EFAULT;
    }
    if (len < 8) {
        return -OA_FD_EINVAL;
    }
    while (e->value == 0) {
        if (e->nonblock) {
            return -OA_FD_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long long out;
    if (e->semaphore) {
        out = 1;
        e->value--;
    } else {
        out = e->value;
        e->value = 0;
    }
    oa_copy(buf, &out, 8);
    return 8;
}

static long oa_eventfd_write(oa_fd_t *f, const void *buf, unsigned long len) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    if (!buf) {
        return -OA_FD_EFAULT;
    }
    if (len != 8) {
        return -OA_FD_EINVAL;
    }
    unsigned long long add = 0;
    oa_copy(&add, buf, 8);
    if (add == ~0ULL) {
        return -OA_FD_EINVAL;
    }
    for (;;) {
        if (add <= (~0ULL - 1ULL) - e->value) {
            e->value += add;
            return 8;
        }
        if (e->nonblock) {
            return -OA_FD_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_eventfd_close(oa_fd_t *f) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    if (e && e->refs > 0) {
        e->refs--;
        if (e->refs == 0) {
            oa_zero(e, sizeof(*e));
        }
    }
    return 0;
}

static int oa_eventfd_poll(oa_fd_t *f) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    int events = 0;
    if (e->value > 0) {
        events |= OA_POLLIN;
    }
    if (e->value < (~0ULL - 1ULL)) {
        events |= OA_POLLOUT;
    }
    return events;
}

static void oa_eventfd_set_nonblock(oa_fd_t *f, int on) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    e->nonblock = on ? 1 : 0;
}

static long oa_eventfd_dup(oa_fd_t *f, int newfd) {
    oa_eventfd_t *e = (oa_eventfd_t *)f->priv;
    return oa_fd_dup_shared(f, newfd, &g_eventfd_ops, &e->refs);
}

static const oa_fd_ops_t g_eventfd_ops = {
    .read = oa_eventfd_read,
    .write = oa_eventfd_write,
    .close = oa_eventfd_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .poll = oa_eventfd_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_eventfd_dup,
    .set_nonblock = oa_eventfd_set_nonblock,
};

/* ---- timerfd ----------------------------------------------------------- */

static long oa_timerfd_read(oa_fd_t *f, void *buf, unsigned long len) {
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    if (!buf) {
        return -OA_FD_EFAULT;
    }
    if (len < 8) {
        return -OA_FD_EINVAL;
    }
    for (;;) {
        oa_timer_expire(t, oa_timer_clock_ms(t->clockid));
        if (t->ticks > 0) {
            break;
        }
        if (t->nonblock || !t->armed) {
            return t->armed ? -OA_FD_EAGAIN : 0;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long long out = t->ticks;
    t->ticks = 0;
    oa_copy(buf, &out, 8);
    return 8;
}

static long oa_timerfd_write(oa_fd_t *f, const void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_timerfd_close(oa_fd_t *f) {
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    if (t && t->refs > 0) {
        t->refs--;
        if (t->refs == 0) {
            oa_zero(t, sizeof(*t));
        }
    }
    return 0;
}

static int oa_timerfd_poll(oa_fd_t *f) {
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    oa_timer_expire(t, oa_timer_clock_ms(t->clockid));
    return t->ticks > 0 ? OA_POLLIN : 0;
}

static void oa_timerfd_set_nonblock(oa_fd_t *f, int on) {
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    t->nonblock = on ? 1 : 0;
}

static long oa_timerfd_dup(oa_fd_t *f, int newfd) {
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    return oa_fd_dup_shared(f, newfd, &g_timerfd_ops, &t->refs);
}

static const oa_fd_ops_t g_timerfd_ops = {
    .read = oa_timerfd_read,
    .write = oa_timerfd_write,
    .close = oa_timerfd_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .poll = oa_timerfd_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_timerfd_dup,
    .set_nonblock = oa_timerfd_set_nonblock,
};

/* ---- pidfd ------------------------------------------------------------- */

static long oa_pidfd_read(oa_fd_t *f, void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_pidfd_write(oa_fd_t *f, const void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_pidfd_close(oa_fd_t *f) {
    oa_pidfd_t *p = (oa_pidfd_t *)f->priv;
    if (p && p->refs > 0) {
        p->refs--;
        if (p->refs == 0) {
            oa_zero(p, sizeof(*p));
        }
    }
    return 0;
}

static int oa_pidfd_poll(oa_fd_t *f) {
    (void)f;
    return 0;
}

static void oa_pidfd_set_nonblock(oa_fd_t *f, int on) {
    oa_pidfd_t *p = (oa_pidfd_t *)f->priv;
    p->nonblock = on ? 1 : 0;
}

static long oa_pidfd_dup(oa_fd_t *f, int newfd) {
    oa_pidfd_t *p = (oa_pidfd_t *)f->priv;
    return oa_fd_dup_shared(f, newfd, &g_pidfd_ops, &p->refs);
}

static const oa_fd_ops_t g_pidfd_ops = {
    .read = oa_pidfd_read,
    .write = oa_pidfd_write,
    .close = oa_pidfd_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .poll = oa_pidfd_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_pidfd_dup,
    .set_nonblock = oa_pidfd_set_nonblock,
};

/* ---- signalfd ---------------------------------------------------------- */

#define OA_SIGNALFD_MAX 4

typedef struct {
    int refs;
    int nonblock;
    unsigned long mask;
} oa_signalfd_t;

static oa_signalfd_t g_signalfds[OA_SIGNALFD_MAX];
static const oa_fd_ops_t g_signalfd_ops;

static void oa_signalfd_store32(unsigned char *raw, unsigned long off,
                                unsigned int value) {
    raw[off] = (unsigned char)(value & 0xffU);
    raw[off + 1] = (unsigned char)((value >> 8) & 0xffU);
    raw[off + 2] = (unsigned char)((value >> 16) & 0xffU);
    raw[off + 3] = (unsigned char)((value >> 24) & 0xffU);
}

static long oa_signalfd_read(oa_fd_t *f, void *buf, unsigned long len) {
    oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
    if (!s || !buf) {
        return -OA_FD_EFAULT;
    }
    if (len < 128) {
        return -OA_FD_EINVAL;
    }
    for (;;) {
        oa_siginfo_t info;
        int sig = oa_sig_accept(s->mask, &info);
        if (sig > 0) {
            unsigned char raw[128];
            oa_zero(raw, sizeof(raw));
            oa_signalfd_store32(raw, 0, (unsigned int)info.signo);
            oa_signalfd_store32(raw, 4, (unsigned int)info.err);
            oa_signalfd_store32(raw, 8, (unsigned int)info.code);
            oa_signalfd_store32(raw, 12, (unsigned int)info.pid);
            oa_signalfd_store32(raw, 16, (unsigned int)info.uid);
            oa_copy(buf, raw, sizeof(raw));
            return 128;
        }
        if (s->nonblock) {
            return -OA_FD_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_signalfd_write(oa_fd_t *f, const void *buf,
                              unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EINVAL;
}

static long oa_signalfd_close(oa_fd_t *f) {
    oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
    if (s && s->refs > 0) {
        s->refs--;
        if (s->refs == 0) {
            oa_zero(s, sizeof(*s));
        }
    }
    return 0;
}

static int oa_signalfd_poll(oa_fd_t *f) {
    oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
    return s && oa_sig_pending_for(s->mask) ? OA_POLLIN : 0;
}

static void oa_signalfd_set_nonblock(oa_fd_t *f, int on) {
    oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
    if (s) {
        s->nonblock = on ? 1 : 0;
    }
}

static long oa_signalfd_dup(oa_fd_t *f, int newfd) {
    oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
    return oa_fd_dup_shared(f, newfd, &g_signalfd_ops, &s->refs);
}

static const oa_fd_ops_t g_signalfd_ops = {
    .read = oa_signalfd_read,
    .write = oa_signalfd_write,
    .close = oa_signalfd_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .poll = oa_signalfd_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_signalfd_dup,
    .set_nonblock = oa_signalfd_set_nonblock,
};

long oa_signalfd(int fd, unsigned long mask, int flags) {
    if (flags & ~(OA_O_NONBLOCK | OA_O_CLOEXEC)) {
        return -OA_FD_EINVAL;
    }
    if (fd >= 0) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (!f || !f->ops || f->ops != &g_signalfd_ops) {
            return -OA_FD_EINVAL;
        }
        oa_signalfd_t *s = (oa_signalfd_t *)f->priv;
        if (flags & OA_O_NONBLOCK) {
            s->nonblock = 1;
        }
        s->mask = mask;
        return fd;
    }
    int idx = -1;
    for (int i = 0; i < OA_SIGNALFD_MAX; i++) {
        if (g_signalfds[i].refs == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        return -OA_FD_EMFILE;
    }
    int newfd = oa_fd_alloc_virtual(&g_signalfd_ops, &g_signalfds[idx]);
    if (newfd < 0) {
        return newfd;
    }
    oa_signalfd_t *s = &g_signalfds[idx];
    oa_zero(s, sizeof(*s));
    s->refs = 1;
    s->mask = mask;
    s->nonblock = (flags & OA_O_NONBLOCK) != 0;
    return newfd;
}

/* ---- public anonymous fd creation ------------------------------------- */

long oa_eventfd2(unsigned int initval, int flags) {
    if (flags & ~(OA_EVENTFD_SEMAPHORE | OA_O_NONBLOCK | OA_O_CLOEXEC)) {
        return -OA_FD_EINVAL;
    }
    int idx = -1;
    for (int i = 0; i < OA_EVENTFD_MAX; i++) {
        if (g_eventfds[i].refs == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        return -OA_FD_EMFILE;
    }
    int fd = oa_fd_alloc_virtual(&g_eventfd_ops, &g_eventfds[idx]);
    if (fd < 0) {
        return fd;
    }
    oa_eventfd_t *e = &g_eventfds[idx];
    oa_zero(e, sizeof(*e));
    e->refs = 1;
    e->nonblock = (flags & OA_O_NONBLOCK) != 0;
    e->semaphore = (flags & OA_EVENTFD_SEMAPHORE) != 0;
    e->value = initval;
    return fd;
}

long oa_timerfd_create(int clockid, int flags) {
    if (flags & ~(OA_O_NONBLOCK | OA_O_CLOEXEC)) {
        return -OA_FD_EINVAL;
    }
    int base = clockid;
    if (base == 8) {
        base = 0;
    } else if (base == 9) {
        base = 7;
    }
    if (base != 0 && base != 1 && base != 7) {
        return -OA_FD_EINVAL;
    }
    int idx = -1;
    for (int i = 0; i < OA_TIMERFD_MAX; i++) {
        if (g_timerfds[i].refs == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        return -OA_FD_EMFILE;
    }
    int fd = oa_fd_alloc_virtual(&g_timerfd_ops, &g_timerfds[idx]);
    if (fd < 0) {
        return fd;
    }
    oa_timerfd_t *t = &g_timerfds[idx];
    oa_zero(t, sizeof(*t));
    t->refs = 1;
    t->clockid = base;
    t->nonblock = (flags & OA_O_NONBLOCK) != 0;
    return fd;
}

long oa_timerfd_settime(int fd, int flags, const oa_itimerspec_t *newv,
                        oa_itimerspec_t *oldv) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || !f->ops || f->ops != &g_timerfd_ops) {
        return -OA_FD_EBADF;
    }
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    if (!newv || (flags & ~(OA_TFD_TIMER_ABSTIME |
                            OA_TFD_TIMER_CANCEL_ON_SET))) {
        return -OA_FD_EINVAL;
    }
    if (newv->it_value.tv_sec < 0 || newv->it_value.tv_nsec < 0 ||
        newv->it_value.tv_nsec >= 1000000000LL ||
        newv->it_interval.tv_sec < 0 ||
        newv->it_interval.tv_nsec < 0 ||
        newv->it_interval.tv_nsec >= 1000000000LL) {
        return -OA_FD_EINVAL;
    }
    long long now = oa_timer_clock_ms(t->clockid);
    oa_timer_expire(t, now);
    if (oldv) {
        if (t->armed && t->next_ms > now) {
            long long rem = t->next_ms - now;
            oldv->it_value.tv_sec = rem / 1000LL;
            oldv->it_value.tv_nsec = (rem % 1000LL) * 1000000LL;
        } else {
            oldv->it_value.tv_sec = 0;
            oldv->it_value.tv_nsec = 0;
        }
        oldv->it_interval.tv_sec = t->interval_ms / 1000LL;
        oldv->it_interval.tv_nsec = (t->interval_ms % 1000LL) * 1000000LL;
    }
    long long value_ms =
        oa_timer_timespec_ms(newv->it_value.tv_sec, newv->it_value.tv_nsec);
    long long interval_ms = oa_timer_timespec_ms(newv->it_interval.tv_sec,
                                                 newv->it_interval.tv_nsec);
    if (value_ms == 0 && interval_ms == 0) {
        t->armed = 0;
        t->next_ms = 0;
        t->interval_ms = 0;
        t->ticks = 0;
        return 0;
    }
    t->interval_ms = interval_ms;
    t->armed = 1;
    t->ticks = 0;
    if (flags & OA_TFD_TIMER_ABSTIME) {
        t->next_ms = value_ms;
    } else {
        t->next_ms = now + value_ms;
    }
    return 0;
}

long oa_timerfd_gettime(int fd, oa_itimerspec_t *cur) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || !f->ops || f->ops != &g_timerfd_ops) {
        return -OA_FD_EBADF;
    }
    oa_timerfd_t *t = (oa_timerfd_t *)f->priv;
    if (!cur) {
        return -OA_FD_EINVAL;
    }
    long long now = oa_timer_clock_ms(t->clockid);
    oa_timer_expire(t, now);
    if (t->armed && t->next_ms > now) {
        long long rem = t->next_ms - now;
        cur->it_value.tv_sec = rem / 1000LL;
        cur->it_value.tv_nsec = (rem % 1000LL) * 1000000LL;
    } else {
        cur->it_value.tv_sec = 0;
        cur->it_value.tv_nsec = 0;
    }
    cur->it_interval.tv_sec = t->interval_ms / 1000LL;
    cur->it_interval.tv_nsec = (t->interval_ms % 1000LL) * 1000000LL;
    return 0;
}

long oa_pidfd_open(int pid, int flags) {
    if (pid <= 0 || (flags & ~(OA_O_NONBLOCK | OA_O_CLOEXEC))) {
        return -OA_FD_EINVAL;
    }
    int idx = -1;
    for (int i = 0; i < OA_PIDFD_MAX; i++) {
        if (g_pidfds[i].refs == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        return -OA_FD_EMFILE;
    }
    int fd = oa_fd_alloc_virtual(&g_pidfd_ops, &g_pidfds[idx]);
    if (fd < 0) {
        return fd;
    }
    oa_pidfd_t *p = &g_pidfds[idx];
    oa_zero(p, sizeof(*p));
    p->refs = 1;
    p->pid = pid;
    p->nonblock = (flags & OA_O_NONBLOCK) != 0;
    return fd;
}

long oa_pidfd_pid(int fd) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || !f->ops || f->ops != &g_pidfd_ops) {
        return -OA_FD_EBADF;
    }
    oa_pidfd_t *p = (oa_pidfd_t *)f->priv;
    return p->pid;
}

long oa_pidfd_send_signal(int pidfd, int sig, int flags) {
    long pid = oa_pidfd_pid(pidfd);
    if (pid < 0) {
        return pid;
    }
    if (flags != 0 || sig < 0 || sig >= 65) {
        return -OA_FD_EINVAL;
    }
    if (sig == 0) {
        return 0;
    }
    return oa_kill(pid, sig);
}

long oa_pidfd_getfd(int pidfd, int targetfd, int flags) {
    long pid = oa_pidfd_pid(pidfd);
    if (pid < 0) {
        return pid;
    }
    if (flags != 0) {
        return -OA_FD_EINVAL;
    }
    if (pid != oa_getpid()) {
        return -OA_FD_EPERM;
    }
    return oa_dup(targetfd);
}

/* ---- /proc/<pid>/stat read-only helper -------------------------------- */

#define OA_PROC_MAX 4
typedef struct {
    int used;
    int offset;
    int len;
    char buf[64];
} oa_proc_file_t;

static oa_proc_file_t g_proc_files[OA_PROC_MAX];
static const oa_fd_ops_t g_proc_ops;

static long oa_proc_read(oa_fd_t *f, void *buf, unsigned long len) {
    oa_proc_file_t *p = (oa_proc_file_t *)f->priv;
    if (!p || !p->used || !buf) {
        return -OA_FD_EBADF;
    }
    if (p->offset >= p->len) {
        return 0;
    }
    unsigned long avail = (unsigned long)(p->len - p->offset);
    unsigned long n = len < avail ? len : avail;
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        out[i] = (unsigned char)p->buf[p->offset + (int)i];
    }
    p->offset += (int)n;
    return (long)n;
}

static long oa_proc_write(oa_fd_t *f, const void *buf, unsigned long len) {
    (void)f;
    (void)buf;
    (void)len;
    return -OA_FD_EBADF;
}

static long oa_proc_close(oa_fd_t *f) {
    oa_proc_file_t *p = (oa_proc_file_t *)f->priv;
    if (p) {
        p->used = 0;
    }
    return 0;
}

static long oa_proc_lseek(oa_fd_t *f, long offset, int whence) {
    oa_proc_file_t *p = (oa_proc_file_t *)f->priv;
    if (!p || !p->used) {
        return -OA_FD_EBADF;
    }
    long base = 0;
    if (whence == 0) {
        base = 0;
    } else if (whence == 1) {
        base = p->offset;
    } else if (whence == 2) {
        base = p->len;
    } else {
        return -OA_FD_EINVAL;
    }
    long next = base + offset;
    if (next < 0) {
        return -OA_FD_EINVAL;
    }
    if (next > p->len) {
        next = p->len;
    }
    p->offset = (int)next;
    return next;
}

static long oa_proc_fstat(oa_fd_t *f, oa_stat_t *st) {
    oa_proc_file_t *p = (oa_proc_file_t *)f->priv;
    if (!p || !p->used) {
        return -OA_FD_EBADF;
    }
    if (!st) {
        return -OA_FD_EFAULT;
    }
    oa_zero(st, sizeof(*st));
    st->type = 1;
    st->size = (unsigned long)p->len;
    st->mode = 0444U;
    return 0;
}

static int oa_proc_poll(oa_fd_t *f) {
    (void)f;
    return OA_POLLIN;
}

static const oa_fd_ops_t g_proc_ops = {
    .read = oa_proc_read,
    .write = oa_proc_write,
    .close = oa_proc_close,
    .lseek = oa_proc_lseek,
    .fstat = oa_proc_fstat,
    .poll = oa_proc_poll,
    .fsync = oa_fd_stub_fsync,
};

static int oa_proc_match_stat(const char *path, int *out_pid) {
    if (!path || path[0] != '/' || path[1] != 'p' || path[2] != 'r' ||
        path[3] != 'o' || path[4] != 'c' || path[5] != '/') {
        return 0;
    }
    const char *p = path + 6;
    int pid = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        pid = pid * 10 + (*p - '0');
        digits++;
        p++;
        if (digits > 6) {
            return 0;
        }
    }
    if (digits == 0 || p[0] != '/' || p[1] != 's' || p[2] != 't' ||
        p[3] != 'a' || p[4] != 't' || p[5] != 0) {
        return 0;
    }
    *out_pid = pid;
    return 1;
}

static long oa_proc_open_stat(int pid, int flags) {
    (void)flags;
    int slot = -1;
    for (int i = 0; i < OA_PROC_MAX; i++) {
        if (!g_proc_files[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -OA_FD_EMFILE;
    }
    oa_proc_file_t *p = &g_proc_files[slot];
    oa_zero(p, sizeof(*p));
    int pos = 0;
    int v = pid;
    char digits[12];
    int dn = 0;
    if (v == 0) {
        digits[dn++] = '0';
    } else {
        while (v > 0 && dn < (int)sizeof(digits)) {
            digits[dn++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (dn > 0 && pos < (int)sizeof(p->buf) - 1) {
        p->buf[pos++] = digits[--dn];
    }
    static const char tail[] =
        " (oa) R 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
    for (unsigned long i = 0; tail[i] && pos < (int)sizeof(p->buf) - 1;
         i++) {
        p->buf[pos++] = tail[i];
    }
    p->buf[pos] = 0;
    p->len = pos;
    p->offset = 0;
    p->used = 1;
    int fd = oa_fd_alloc_virtual(&g_proc_ops, p);
    if (fd < 0) {
        p->used = 0;
        return fd;
    }
    return fd;
}

/* ---- generic fd entry points ------------------------------------------ */

static oa_fd_t *oa_fd_get(int fd) {
    oa_fd_t *f = oa_fd_slot(fd);
    return f && f->ops ? f : 0;
}

long oa_open(const char *path, int flags, int mode) {
    long fd = -1;
    int proc_pid = 0;
    if (oa_proc_match_stat(path, &proc_pid)) {
        return oa_proc_open_stat(proc_pid, flags);
    }
    if (oa_fd_device_open_path(path, flags, &fd)) {
        return fd;
    }
    if (!oa_backend_fd_ops.open) {
        return -OA_FD_ENOTSUP;
    }
    return oa_backend_fd_ops.open(path, flags, mode);
}

long oa_close(int fd) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || !f->ops) {
        return -OA_FD_EBADF;
    }
    return oa_fd_close_slot(fd);
}

long oa_read(int fd, void *buf, unsigned long len) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->read(f, buf, len) : -OA_FD_EBADF;
}

long oa_write(int fd, const void *buf, unsigned long len) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->write(f, buf, len) : -OA_FD_EBADF;
}

long oa_write_sync(int fd, const void *buf, unsigned long len) {
    oa_fd_t *f = oa_fd_get(fd);
    if (!f) {
        return -OA_FD_EBADF;
    }
    if (f->ops->write_sync) {
        return f->ops->write_sync(f, buf, len);
    }
    return f->ops->write(f, buf, len);
}

long oa_lseek(int fd, long offset, int whence) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->lseek(f, offset, whence) : -OA_FD_EBADF;
}

long oa_fstat(int fd, oa_stat_t *st) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->fstat(f, st) : -OA_FD_EBADF;
}

long oa_ioctl(int fd, unsigned long request, void *arg) {
    oa_fd_t *f = oa_fd_get(fd);
    if (!f) {
        return -OA_FD_EBADF;
    }
    if (!f->ops->ioctl) {
        return -OA_FD_ENOTTY;
    }
    return f->ops->ioctl(f, request, arg);
}

long oa_fsync(int fd) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->fsync(f) : -OA_FD_EBADF;
}

long oa_dup(int fd) {
    oa_fd_t *f = oa_fd_get(fd);
    return f ? f->ops->dup(f, -1) : -OA_FD_EBADF;
}

long oa_dup2(int oldfd, int newfd) {
    oa_fd_t *f = oa_fd_get(oldfd);
    if (!f || newfd < 0) {
        return -OA_FD_EBADF;
    }
    if (oldfd == newfd) {
        return newfd;
    }
    return f->ops->dup(f, newfd);
}

int oa_fd_poll(int fd) {
    oa_fd_t *f = oa_fd_get(fd);
    if (!f || !f->ops->poll) {
        return -1;
    }
    return f->ops->poll(f);
}

void oa_fd_set_nonblock(int fd, int on) {
    oa_fd_t *f = oa_fd_get(fd);
    if (f && f->ops->set_nonblock) {
        f->ops->set_nonblock(f, on);
    }
}
