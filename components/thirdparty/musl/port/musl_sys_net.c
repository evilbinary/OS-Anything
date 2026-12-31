/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * musl syscall group: socket entry points.  The upstream musl network
 * sources issue Linux socket syscalls; translate them to the libuser
 * AF_UNIX socket backend so the standard musl objects stay unchanged.
 */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include "libuser.h"
#include "musl_internal.h"

static long musl_net_sendmsg(long fd, const struct msghdr *msg, int flags) {
    if (!msg) {
        return -EFAULT;
    }
    if (msg->msg_control && msg->msg_controllen) {
        return -EOPNOTSUPP;
    }
    if (msg->msg_iovlen > 1024) {
        return -EINVAL;
    }
    unsigned long total = 0;
    for (size_t i = 0; i < msg->msg_iovlen; i++) {
        const struct iovec *iov = &msg->msg_iov[i];
        if (iov->iov_len > (unsigned long)LONG_MAX - total) {
            return -EINVAL;
        }
        total += (unsigned long)iov->iov_len;
    }
    if (total == 0) {
        return oa_socket_sendto((int)fd, "", 0, flags,
                                msg->msg_name, (int)msg->msg_namelen);
    }
    unsigned char *buf = (unsigned char *)malloc(total);
    if (!buf) {
        return -ENOMEM;
    }
    unsigned long off = 0;
    for (size_t i = 0; i < msg->msg_iovlen; i++) {
        const struct iovec *iov = &msg->msg_iov[i];
        if (iov->iov_len) {
            memcpy(buf + off, iov->iov_base, iov->iov_len);
            off += (unsigned long)iov->iov_len;
        }
    }
    long rc = oa_socket_sendto((int)fd, buf, total, flags,
                               msg->msg_name, (int)msg->msg_namelen);
    free(buf);
    return rc;
}

static long musl_net_recvmsg(long fd, struct msghdr *msg, int flags) {
    if (!msg) {
        return -EFAULT;
    }
    if (msg->msg_iovlen > 1024) {
        return -EINVAL;
    }
    unsigned long total = 0;
    for (size_t i = 0; i < msg->msg_iovlen; i++) {
        const struct iovec *iov = &msg->msg_iov[i];
        if (iov->iov_len > (unsigned long)LONG_MAX - total) {
            return -EINVAL;
        }
        total += (unsigned long)iov->iov_len;
    }
    unsigned char *buf = total ? (unsigned char *)malloc(total) : 0;
    if (total && !buf) {
        return -ENOMEM;
    }
    unsigned int namelen = msg->msg_namelen;
    long rc = oa_socket_recvfrom((int)fd, buf ? (void *)buf : (void *)"",
                                 total, flags, msg->msg_name,
                                 msg->msg_name ? &namelen : 0);
    if (rc >= 0) {
        unsigned long copied = (unsigned long)rc;
        unsigned long off = 0;
        for (size_t i = 0; i < msg->msg_iovlen && copied > 0; i++) {
            struct iovec *iov = &msg->msg_iov[i];
            unsigned long n = (unsigned long)iov->iov_len;
            if (n > copied) {
                n = copied;
            }
            if (n) {
                memcpy(iov->iov_base, buf + off, n);
                off += n;
                copied -= n;
            }
        }
        msg->msg_flags = 0;
        if (msg->msg_name) {
            msg->msg_namelen = namelen;
        }
    }
    free(buf);
    return rc;
}

long musl_sys_net(long nr, long a0, long a1, long a2, long a3,
                  long a4, long a5) {
    switch (nr) {
    case SYS_socket:
        return oa_socket((int)a0, (int)a1, (int)a2);
    case SYS_socketpair:
        return oa_socketpair((int)a0, (int)a1, (int)a2,
                             (int *)(unsigned long)a3);
    case SYS_bind:
        return oa_socket_bind((int)a0, (const void *)(unsigned long)a1,
                              (int)a2);
    case SYS_listen:
        return oa_socket_listen((int)a0, (int)a1);
    case SYS_accept:
        return oa_socket_accept((int)a0, (void *)(unsigned long)a1,
                                (unsigned int *)(unsigned long)a2, 0);
    case SYS_accept4:
        return oa_socket_accept((int)a0, (void *)(unsigned long)a1,
                                (unsigned int *)(unsigned long)a2,
                                (int)a3);
    case SYS_connect:
        return oa_socket_connect((int)a0,
                                 (const void *)(unsigned long)a1,
                                 (int)a2);
    case SYS_getsockname:
        return oa_socket_getsockname(
            (int)a0, (void *)(unsigned long)a1,
            (unsigned int *)(unsigned long)a2);
    case SYS_getpeername:
        return oa_socket_getpeername(
            (int)a0, (void *)(unsigned long)a1,
            (unsigned int *)(unsigned long)a2);
    case SYS_sendto:
        return oa_socket_sendto(
            (int)a0, (const void *)(unsigned long)a1, (unsigned long)a2,
            (int)a3, (const void *)(unsigned long)a4, (int)a5);
    case SYS_recvfrom:
        return oa_socket_recvfrom(
            (int)a0, (void *)(unsigned long)a1, (unsigned long)a2,
            (int)a3, (void *)(unsigned long)a4,
            (unsigned int *)(unsigned long)a5);
    case SYS_setsockopt:
        return oa_socket_setsockopt(
            (int)a0, (int)a1, (int)a2,
            (const void *)(unsigned long)a3, (unsigned int)a4);
    case SYS_getsockopt:
        return oa_socket_getsockopt(
            (int)a0, (int)a1, (int)a2, (void *)(unsigned long)a3,
            (unsigned int *)(unsigned long)a4);
    case SYS_shutdown:
        return oa_socket_shutdown((int)a0, (int)a1);
    case SYS_sendmsg:
        return musl_net_sendmsg((long)a0,
                                (const struct msghdr *)(unsigned long)a1,
                                (int)a2);
    case SYS_recvmsg:
        return musl_net_recvmsg((long)a0,
                                (struct msghdr *)(unsigned long)a1,
                                (int)a2);
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
