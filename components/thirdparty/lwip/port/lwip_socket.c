/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal POSIX socket provider for the lwIP NO_SYS raw port.  It exposes
 * AF_INET SOCK_RAW IPPROTO_ICMP sockets so standard musl socket calls can be
 * used by EL0 commands such as ping-musl.  The provider is linked into apps
 * that require tcpip.v1 and is discovered by libuser through the optional
 * oa_net_socket_provider hook.
 */

#include "lwip_port.h"
#include "lwip/opt.h"
#include "lwip/pbuf.h"
#include "lwip/raw.h"
#include "lwip/ip_addr.h"
#include "lwip/ip4_addr.h"
#include "lwip/def.h"
#include "lwip/err.h"

#include "libuser.h"
#include "libuser_fd.h"

#define OA_LWIP_AF_INET 2
#define OA_LWIP_SOCK_RAW 3
#define OA_LWIP_IPPROTO_ICMP 1
#define OA_LWIP_IPPROTO_RAW 255
#define OA_LWIP_SOCK_NONBLOCK 0x800
#define OA_LWIP_SOCK_CLOEXEC 0x80000
#define OA_LWIP_MSG_DONTWAIT 0x40
#define OA_LWIP_SOCK_TYPE_MASK 0xF

#define OA_LWIP_SOL_SOCKET 1
#define OA_LWIP_SO_TYPE 3
#define OA_LWIP_SO_ERROR 4
#define OA_LWIP_SO_SNDBUF 7
#define OA_LWIP_SO_RCVBUF 8
#define OA_LWIP_SO_ACCEPTCONN 30
#define OA_LWIP_SO_PROTOCOL 38
#define OA_LWIP_SO_DOMAIN 39

#define OA_LWIP_EBADF 9
#define OA_LWIP_EAGAIN 11
#define OA_LWIP_ENOMEM 12
#define OA_LWIP_EFAULT 14
#define OA_LWIP_EINVAL 22
#define OA_LWIP_EMFILE 24
#define OA_LWIP_ENOSYS 38
#define OA_LWIP_ENOTSOCK 88
#define OA_LWIP_EMSGSIZE 90
#define OA_LWIP_ENOPROTOOPT 92
#define OA_LWIP_EPROTONOSUPPORT 93
#define OA_LWIP_EOPNOTSUPP 95
#define OA_LWIP_EAFNOSUPPORT 97
#define OA_LWIP_ENOTCONN 107
#define OA_LWIP_ENETUNREACH 101
#define OA_LWIP_ENOBUFS 105
#define OA_LWIP_EINTR 4
#define OA_LWIP_EDESTADDRREQ 89

#define OA_LWIP_SOCK_MAX 4
#define OA_LWIP_QUEUE_LEN 4
#define OA_LWIP_PKT_MAX 1600

typedef struct {
    int used;
    int nonblock;
    int connected;
    u32_t peer_addr;
    struct raw_pcb *pcb;
    int qhead;
    int qtail;
    int qcount;
    u16_t qlen[OA_LWIP_QUEUE_LEN];
    u32_t qaddr[OA_LWIP_QUEUE_LEN];
    unsigned char qdata[OA_LWIP_QUEUE_LEN][OA_LWIP_PKT_MAX];
} oa_lwip_sock_t;

static oa_lwip_sock_t g_oa_lwip_socks[OA_LWIP_SOCK_MAX];
static const oa_fd_ops_t oa_lwip_sock_ops;

static void oa_lwip_zero(void *ptr, unsigned long len) {
    unsigned char *p = (unsigned char *)ptr;
    for (unsigned long i = 0; i < len; i++) {
        p[i] = 0;
    }
}

static void oa_lwip_copy(void *dst, const void *src, unsigned long len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < len; i++) {
        d[i] = s[i];
    }
}

static oa_lwip_sock_t *oa_lwip_sock_of_fd(int fd) {
    oa_fd_t *f = oa_fd_slot(fd);
    if (!f || f->ops != &oa_lwip_sock_ops) {
        return 0;
    }
    return (oa_lwip_sock_t *)f->priv;
}

static unsigned int oa_lwip_sock_ipv4_bytes(const unsigned char *addr,
                                            int addrlen, int *ok) {
    *ok = 0;
    if (!addr || addrlen < 8) {
        return 0;
    }
    unsigned int family = (unsigned int)addr[0] |
                          ((unsigned int)addr[1] << 8);
    if (family != OA_LWIP_AF_INET) {
        return 0;
    }
    unsigned int ip = 0;
    oa_lwip_copy(&ip, addr + 4, 4);
    *ok = 1;
    return ip;
}

static u8_t oa_lwip_raw_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p,
                             const ip_addr_t *addr) {
    (void)pcb;
    oa_lwip_sock_t *s = (oa_lwip_sock_t *)arg;
    if (!s || !s->used || !p) {
        return 0;
    }
    /* On a loopback netif our own ICMP echo request comes back into
     * ip4_input().  Let lwIP's icmp_input() consume it and generate the
     * echo reply instead of queueing the request to the raw socket. */
    if (p->len >= 29 && p->payload) {
        const unsigned char *raw = (const unsigned char *)p->payload;
        unsigned int ihl = (unsigned int)(raw[0] & 0x0fU) * 4U;
        if ((raw[0] >> 4) == 4 && raw[9] == OA_LWIP_IPPROTO_ICMP &&
            ihl >= 20 && p->len >= ihl + 1 && raw[ihl] == 8) {
            return 0;
        }
    }
    if (s->qcount >= OA_LWIP_QUEUE_LEN || p->tot_len > OA_LWIP_PKT_MAX) {
        return 0;
    }
    u16_t copied = pbuf_copy_partial(
        p, s->qdata[s->qtail], p->tot_len, 0);
    if (copied != p->tot_len) {
        return 0;
    }
    s->qlen[s->qtail] = p->tot_len;
    u32_t src = 0;
    if (addr && IP_IS_V4(addr)) {
        src = ip4_addr_get_u32(ip_2_ip4(addr));
    }
    s->qaddr[s->qtail] = src;
    s->qtail = (s->qtail + 1) % OA_LWIP_QUEUE_LEN;
    s->qcount++;
    pbuf_free(p);
    return 1;
}

static long oa_lwip_sock_recv(oa_lwip_sock_t *s, void *buf,
                              unsigned long len, int flags, void *addr,
                              unsigned int *addrlen) {
    if (!s || !s->used) {
        return -OA_LWIP_ENOTSOCK;
    }
    if (!buf && len > 0) {
        return -OA_LWIP_EFAULT;
    }
    int nonblock = s->nonblock || ((flags & OA_LWIP_MSG_DONTWAIT) != 0);
    for (;;) {
        if (tcpip_poll() < 0) {
            return -OA_LWIP_ENOTCONN;
        }
        if (s->qcount > 0) {
            int head = s->qhead;
            unsigned long pkt_len = s->qlen[head];
            unsigned long n = len < pkt_len ? len : pkt_len;
            if (n > 0) {
                oa_lwip_copy(buf, s->qdata[head], n);
            }
            if (addr && addrlen) {
                unsigned char sa[16];
                oa_lwip_zero(sa, sizeof(sa));
                sa[0] = OA_LWIP_AF_INET;
                sa[1] = 0;
                u32_t src = s->qaddr[head];
                oa_lwip_copy(sa + 4, &src, 4);
                unsigned int cap = *addrlen;
                unsigned int out = cap < sizeof(sa) ? cap
                                                    : (unsigned int)sizeof(sa);
                if (out > 0) {
                    oa_lwip_copy(addr, sa, out);
                }
                *addrlen = (unsigned int)sizeof(sa);
            }
            s->qhead = (s->qhead + 1) % OA_LWIP_QUEUE_LEN;
            s->qcount--;
            return (long)n;
        }
        if (nonblock) {
            return -OA_LWIP_EAGAIN;
        }
        long rc = oa_sleep_ms(1);
        if (rc == -OA_LWIP_EINTR) {
            return -OA_LWIP_EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

static long oa_lwip_sock_send(oa_lwip_sock_t *s, const void *buf,
                              unsigned long len, const void *addr,
                              int addrlen) {
    if (!s || !s->used || !s->pcb) {
        return -OA_LWIP_ENOTSOCK;
    }
    if (!buf && len > 0) {
        return -OA_LWIP_EFAULT;
    }
    if (len > 0xffffUL) {
        return -OA_LWIP_EMSGSIZE;
    }
    int ok = 0;
    unsigned int dest = oa_lwip_sock_ipv4_bytes(
        (const unsigned char *)addr, addrlen, &ok);
    if (!ok) {
        if (s->connected) {
            dest = s->peer_addr;
        } else {
            return -OA_LWIP_EINVAL;
        }
    }
    if (len == 0) {
        return 0;
    }
    struct pbuf *p = pbuf_alloc(PBUF_IP, (u16_t)len, PBUF_RAM);
    if (!p) {
        return -OA_LWIP_ENOBUFS;
    }
    if (pbuf_take(p, buf, (u16_t)len) != ERR_OK) {
        pbuf_free(p);
        return -OA_LWIP_ENOMEM;
    }
    ip4_addr_t d4;
    d4.addr = dest;
    ip_addr_t dst;
    ip_addr_copy_from_ip4(dst, d4);
    err_t err = raw_sendto(s->pcb, p, &dst);
    pbuf_free(p);
    if (err == ERR_OK) {
        return (long)len;
    }
    if (err == ERR_RTE || err == ERR_VAL) {
        return -OA_LWIP_ENETUNREACH;
    }
    if (err == ERR_MEM) {
        return -OA_LWIP_ENOBUFS;
    }
    return -OA_LWIP_EOPNOTSUPP;
}

static long oa_lwip_fd_read(oa_fd_t *f, void *buf, unsigned long len) {
    return oa_lwip_sock_recv((oa_lwip_sock_t *)f->priv, buf, len, 0, 0, 0);
}

static long oa_lwip_fd_write(oa_fd_t *f, const void *buf,
                             unsigned long len) {
    oa_lwip_sock_t *s = (oa_lwip_sock_t *)f->priv;
    if (!s || !s->connected) {
        return -OA_LWIP_EDESTADDRREQ;
    }
    return oa_lwip_sock_send(s, buf, len, 0, 0);
}

static long oa_lwip_fd_close(oa_fd_t *f) {
    oa_lwip_sock_t *s = (oa_lwip_sock_t *)f->priv;
    if (!s || !s->used) {
        return -OA_LWIP_EBADF;
    }
    if (s->pcb) {
        raw_remove(s->pcb);
        s->pcb = 0;
    }
    oa_lwip_zero(s, sizeof(*s));
    return 0;
}

static int oa_lwip_fd_poll(oa_fd_t *f) {
    oa_lwip_sock_t *s = (oa_lwip_sock_t *)f->priv;
    if (!s || !s->used) {
        return -1;
    }
    (void)tcpip_poll();
    int events = OA_POLLOUT;
    if (s->qcount > 0) {
        events |= OA_POLLIN;
    }
    return events;
}

static void oa_lwip_fd_set_nonblock(oa_fd_t *f, int on) {
    oa_lwip_sock_t *s = (oa_lwip_sock_t *)f->priv;
    if (s) {
        s->nonblock = on ? 1 : 0;
    }
}

static long oa_lwip_fd_dup(oa_fd_t *f, int newfd) {
    (void)f;
    (void)newfd;
    return -OA_LWIP_EOPNOTSUPP;
}

static const oa_fd_ops_t oa_lwip_sock_ops = {
    .read = oa_lwip_fd_read,
    .write = oa_lwip_fd_write,
    .close = oa_lwip_fd_close,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .poll = oa_lwip_fd_poll,
    .fsync = oa_fd_stub_fsync,
    .dup = oa_lwip_fd_dup,
    .set_nonblock = oa_lwip_fd_set_nonblock,
};

static long oa_lwip_sock_open(int domain, int type, int protocol) {
    if (domain != OA_LWIP_AF_INET) {
        return -OA_LWIP_EAFNOSUPPORT;
    }
    int flags = type & ~OA_LWIP_SOCK_TYPE_MASK;
    if (flags & ~(OA_LWIP_SOCK_NONBLOCK | OA_LWIP_SOCK_CLOEXEC)) {
        return -OA_LWIP_EINVAL;
    }
    int kind = type & OA_LWIP_SOCK_TYPE_MASK;
    if (kind != OA_LWIP_SOCK_RAW) {
        return -OA_LWIP_EPROTONOSUPPORT;
    }
    if (protocol != OA_LWIP_IPPROTO_ICMP &&
        protocol != OA_LWIP_IPPROTO_RAW) {
        return -OA_LWIP_EPROTONOSUPPORT;
    }
    if (!tcpip_have_ip()) {
        int rc = tcpip_init("net0");
        if (rc < 0) {
            return rc;
        }
    }
    int slot = -1;
    for (int i = 0; i < OA_LWIP_SOCK_MAX; i++) {
        if (!g_oa_lwip_socks[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -OA_LWIP_EMFILE;
    }
    oa_lwip_sock_t *s = &g_oa_lwip_socks[slot];
    oa_lwip_zero(s, sizeof(*s));
    s->used = 1;
    s->nonblock = (flags & OA_LWIP_SOCK_NONBLOCK) != 0;
    s->pcb = raw_new((u8_t)protocol);
    if (!s->pcb) {
        s->used = 0;
        return -OA_LWIP_ENOMEM;
    }
    raw_recv(s->pcb, oa_lwip_raw_recv, s);
    if (raw_bind(s->pcb, IP_ADDR_ANY) != ERR_OK) {
        raw_remove(s->pcb);
        s->pcb = 0;
        s->used = 0;
        return -OA_LWIP_EINVAL;
    }
    int fd = oa_fd_alloc_virtual(&oa_lwip_sock_ops, s);
    if (fd < 0) {
        raw_remove(s->pcb);
        s->pcb = 0;
        s->used = 0;
        return fd;
    }
    return fd;
}

static long oa_lwip_sock_sendto(int fd, const void *buf, unsigned long len,
                                int flags, const void *addr, int addrlen) {
    (void)flags;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return oa_lwip_sock_send(s, buf, len, addr, addrlen);
}

static long oa_lwip_sock_recvfrom(int fd, void *buf, unsigned long len,
                                  int flags, void *addr,
                                  unsigned int *addrlen) {
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return oa_lwip_sock_recv(s, buf, len, flags, addr, addrlen);
}

static long oa_lwip_sock_getsockopt(int fd, int level, int optname,
                                    void *optval, unsigned int *optlen) {
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    if (!optval || !optlen) {
        return -OA_LWIP_EFAULT;
    }
    if (*optlen < sizeof(int)) {
        return -OA_LWIP_EINVAL;
    }
    if (level != OA_LWIP_SOL_SOCKET) {
        return -OA_LWIP_ENOPROTOOPT;
    }
    int value = 0;
    switch (optname) {
    case OA_LWIP_SO_TYPE:
        value = OA_LWIP_SOCK_RAW;
        break;
    case OA_LWIP_SO_ERROR:
        value = 0;
        break;
    case OA_LWIP_SO_SNDBUF:
    case OA_LWIP_SO_RCVBUF:
        value = 4096;
        break;
    case OA_LWIP_SO_ACCEPTCONN:
        value = 0;
        break;
    case OA_LWIP_SO_PROTOCOL:
        value = OA_LWIP_IPPROTO_ICMP;
        break;
    case OA_LWIP_SO_DOMAIN:
        value = OA_LWIP_AF_INET;
        break;
    default:
        return -OA_LWIP_ENOPROTOOPT;
    }
    oa_lwip_copy(optval, &value, sizeof(value));
    *optlen = (unsigned int)sizeof(int);
    return 0;
}

static long oa_lwip_sock_setsockopt(int fd, int level, int optname,
                                    const void *optval, unsigned int optlen) {
    (void)level;
    (void)optname;
    (void)optval;
    (void)optlen;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return 0;
}

static long oa_lwip_sock_shutdown(int fd, int how) {
    (void)how;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return 0;
}

static long oa_lwip_sock_connect(int fd, const void *addr, int addrlen) {
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    int ok = 0;
    unsigned int peer = oa_lwip_sock_ipv4_bytes(
        (const unsigned char *)addr, addrlen, &ok);
    if (!ok) {
        return -OA_LWIP_EINVAL;
    }
    s->peer_addr = peer;
    s->connected = 1;
    return 0;
}

static long oa_lwip_sock_bind(int fd, const void *addr, int addrlen) {
    (void)addr;
    (void)addrlen;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return 0;
}

static long oa_lwip_sock_listen(int fd, int backlog) {
    (void)backlog;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return -OA_LWIP_EOPNOTSUPP;
}

static long oa_lwip_sock_accept(int fd, void *addr, unsigned int *addrlen,
                                int flags) {
    (void)addr;
    (void)addrlen;
    (void)flags;
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    return -OA_LWIP_EOPNOTSUPP;
}

static long oa_lwip_sock_getsockname(int fd, void *addr,
                                     unsigned int *addrlen) {
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    if (!addr || !addrlen) {
        return -OA_LWIP_EFAULT;
    }
    (void)tcpip_poll();
    unsigned char sa[16];
    oa_lwip_zero(sa, sizeof(sa));
    sa[0] = OA_LWIP_AF_INET;
    sa[1] = 0;
    unsigned int ip = tcpip_local_ipv4();
    oa_lwip_copy(sa + 4, &ip, 4);
    unsigned int cap = *addrlen;
    unsigned int out = cap < sizeof(sa) ? cap : (unsigned int)sizeof(sa);
    if (out > 0) {
        oa_lwip_copy(addr, sa, out);
    }
    *addrlen = (unsigned int)sizeof(sa);
    return 0;
}

static long oa_lwip_sock_getpeername(int fd, void *addr,
                                     unsigned int *addrlen) {
    oa_lwip_sock_t *s = oa_lwip_sock_of_fd(fd);
    if (!s) {
        return -OA_LWIP_ENOTSOCK;
    }
    if (!s->connected) {
        return -OA_LWIP_ENOTCONN;
    }
    if (!addr || !addrlen) {
        return -OA_LWIP_EFAULT;
    }
    unsigned char sa[16];
    oa_lwip_zero(sa, sizeof(sa));
    sa[0] = OA_LWIP_AF_INET;
    sa[1] = 0;
    u32_t peer = s->peer_addr;
    oa_lwip_copy(sa + 4, &peer, 4);
    unsigned int cap = *addrlen;
    unsigned int out = cap < sizeof(sa) ? cap : (unsigned int)sizeof(sa);
    if (out > 0) {
        oa_lwip_copy(addr, sa, out);
    }
    *addrlen = (unsigned int)sizeof(sa);
    return 0;
}

static const oa_net_socket_provider_t g_oa_lwip_socket_provider = {
    .open = oa_lwip_sock_open,
    .sendto = oa_lwip_sock_sendto,
    .recvfrom = oa_lwip_sock_recvfrom,
    .getsockopt = oa_lwip_sock_getsockopt,
    .setsockopt = oa_lwip_sock_setsockopt,
    .shutdown = oa_lwip_sock_shutdown,
    .connect = oa_lwip_sock_connect,
    .bind = oa_lwip_sock_bind,
    .listen = oa_lwip_sock_listen,
    .accept = oa_lwip_sock_accept,
    .getsockname = oa_lwip_sock_getsockname,
    .getpeername = oa_lwip_sock_getpeername,
};

const oa_net_socket_provider_t *oa_net_socket_provider =
    &g_oa_lwip_socket_provider;
