/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Internal file-descriptor table and per-fd operation vtable shared by
 * libuser sources and backends.
 */

#ifndef OA_LIBUSER_FD_H
#define OA_LIBUSER_FD_H

#include "libuser.h"

#define OA_FD_BACKEND_MAX 16
#define OA_FD_MAX 40

typedef struct oa_fd oa_fd_t;

typedef struct oa_fd_ops {
    /* Native backend open provider; device fd classes use their own
     * registered open handler instead. */
    long (*open)(const char *path, int flags, int mode);
    long (*read)(oa_fd_t *f, void *buf, unsigned long len);
    long (*write)(oa_fd_t *f, const void *buf, unsigned long len);
    long (*write_sync)(oa_fd_t *f, const void *buf, unsigned long len);
    long (*close)(oa_fd_t *f);
    long (*lseek)(oa_fd_t *f, long offset, int whence);
    long (*fstat)(oa_fd_t *f, oa_stat_t *st);
    long (*ioctl)(oa_fd_t *f, unsigned long request, void *arg);
    long (*mmap)(oa_fd_t *f, unsigned long len, int prot, int flags,
                 long long off);
    long (*munmap)(oa_fd_t *f, void *addr, unsigned long len);
    int (*poll)(oa_fd_t *f);
    long (*fsync)(oa_fd_t *f);
    long (*dup)(oa_fd_t *f, int newfd);
    void (*set_nonblock)(oa_fd_t *f, int on);
    void (*fork_child)(oa_fd_t *f);
    void (*fork_abort)(oa_fd_t *f);
    void (*fork_child_post)(oa_fd_t *f);
} oa_fd_ops_t;

struct oa_fd {
    const oa_fd_ops_t *ops;
    void *priv;
    int fd;
    int reserved;
};

oa_fd_t *oa_fd_slot(int fd);
int oa_fd_alloc_virtual(const oa_fd_ops_t *ops, void *priv);
int oa_fd_install_virtual(int fd, const oa_fd_ops_t *ops, void *priv);
void oa_fd_bind_native(int fd);
long oa_fd_dup_shared(oa_fd_t *f, int newfd, const oa_fd_ops_t *ops,
                      int *refs);
void oa_virtual_fds_fork(void);
void oa_virtual_fds_fork_abort(void);
void oa_virtual_fds_fork_child_post(void);
void oa_virtual_fds_close_all(void);

long oa_fd_stub_lseek(oa_fd_t *f, long offset, int whence);
long oa_fd_stub_fstat(oa_fd_t *f, oa_stat_t *st);
long oa_fd_stub_fsync(oa_fd_t *f);

/* mmap.c hook called when a virtual fd is closed. */
void oa_mmap_forget_fd(int fd);

int oa_sig_pending_for(unsigned long mask);
int oa_sig_accept(unsigned long mask, oa_siginfo_t *info);

extern const oa_fd_ops_t oa_backend_fd_ops;

#endif
