/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Small user-space epoll registry built on top of oa_poll().  It lives in
 * libuser so the musl port only translates epoll ABI structures.
 */

#include "libuser.h"

#define OA_EPOLL_MAX 4
#define OA_EPOLL_FDS 8
#define OA_EPOLL_FD_BASE 24

typedef struct {
    int used;
    int fd;
    unsigned int events;
    unsigned long long data;
} oa_epoll_item_t;

typedef struct {
    int used;
    oa_epoll_item_t items[OA_EPOLL_FDS];
} oa_epoll_inst_t;

static oa_epoll_inst_t g_epolls[OA_EPOLL_MAX];

static oa_epoll_inst_t *oa_epoll_get(int epfd) {
    int slot = epfd - OA_EPOLL_FD_BASE;
    if (slot < 0 || slot >= OA_EPOLL_MAX || !g_epolls[slot].used) {
        return 0;
    }
    return &g_epolls[slot];
}

long oa_epoll_create1(int flags) {
    (void)flags;
    for (int i = 0; i < OA_EPOLL_MAX; i++) {
        if (!g_epolls[i].used) {
            unsigned char *raw = (unsigned char *)&g_epolls[i];
            for (unsigned long j = 0; j < sizeof(g_epolls[i]); j++) {
                raw[j] = 0;
            }
            g_epolls[i].used = 1;
            return OA_EPOLL_FD_BASE + i;
        }
    }
    return -24;
}

long oa_epoll_ctl(int epfd, int op, int fd, const oa_epoll_event_t *event) {
    oa_epoll_inst_t *ep = oa_epoll_get(epfd);
    if (!ep || fd < 0) {
        return -9;
    }
    int slot = -1;
    for (int i = 0; i < OA_EPOLL_FDS; i++) {
        if (ep->items[i].used && ep->items[i].fd == fd) {
            slot = i;
            break;
        }
    }
    if (op == OA_EPOLL_CTL_ADD) {
        if (!event || slot >= 0) {
            return slot >= 0 ? -17 : -22;
        }
        for (int i = 0; i < OA_EPOLL_FDS; i++) {
            if (!ep->items[i].used) {
                ep->items[i].used = 1;
                ep->items[i].fd = fd;
                ep->items[i].events = event->events;
                ep->items[i].data = event->data;
                return 0;
            }
        }
        return -12;
    }
    if (op == OA_EPOLL_CTL_MOD) {
        if (!event || slot < 0) {
            return !event ? -22 : -2;
        }
        ep->items[slot].events = event->events;
        ep->items[slot].data = event->data;
        return 0;
    }
    if (op == OA_EPOLL_CTL_DEL) {
        if (slot < 0) {
            return -2;
        }
        ep->items[slot].used = 0;
        return 0;
    }
    return -22;
}

static unsigned int oa_epoll_want(unsigned int events) {
    unsigned int want = 0;
    if (events & (OA_EPOLLIN | OA_EPOLLRDHUP)) {
        want |= OA_POLLIN;
    }
    if (events & OA_EPOLLOUT) {
        want |= OA_POLLOUT;
    }
    if (events & OA_EPOLLPRI) {
        want |= OA_POLLPRI;
    }
    return want;
}

static unsigned int oa_epoll_got(unsigned int events, unsigned int rev) {
    unsigned int out = 0;
    if ((rev & OA_POLLIN) && (events & (OA_EPOLLIN | OA_EPOLLRDHUP))) {
        out |= OA_EPOLLIN;
    }
    if ((rev & OA_POLLOUT) && (events & OA_EPOLLOUT)) {
        out |= OA_EPOLLOUT;
    }
    if ((rev & OA_POLLPRI) && (events & OA_EPOLLPRI)) {
        out |= OA_EPOLLPRI;
    }
    if (rev & OA_POLLHUP) {
        out |= OA_EPOLLHUP;
    }
    if ((rev & OA_POLLERR) || (rev & OA_POLLNVAL)) {
        out |= OA_EPOLLERR;
    }
    return out;
}

long oa_epoll_wait(int epfd, oa_epoll_event_t *events, int maxevents,
                   long timeout_ms) {
    oa_epoll_inst_t *ep = oa_epoll_get(epfd);
    if (!ep || maxevents <= 0 || (!events && maxevents > 0)) {
        return -22;
    }
    for (;;) {
        oa_pollfd_t pfds[OA_EPOLL_FDS];
        int map[OA_EPOLL_FDS];
        unsigned long count = 0;
        for (int i = 0; i < OA_EPOLL_FDS; i++) {
            if (!ep->items[i].used) {
                continue;
            }
            pfds[count].fd = ep->items[i].fd;
            pfds[count].events = oa_epoll_want(ep->items[i].events);
            pfds[count].revents = 0;
            map[count] = i;
            count++;
        }
        long rc = oa_poll(count ? pfds : 0, count, timeout_ms);
        if (rc < 0) {
            return rc;
        }
        if (rc == 0) {
            return 0;
        }
        int n = 0;
        for (unsigned long j = 0; j < count && n < maxevents; j++) {
            if (pfds[j].revents == 0) {
                continue;
            }
            oa_epoll_item_t *item = &ep->items[map[j]];
            unsigned int rev = oa_epoll_got(item->events, pfds[j].revents);
            if (rev) {
                events[n].events = rev;
                events[n].data = item->data;
                n++;
            }
        }
        if (n > 0 || timeout_ms == 0) {
            return n;
        }
    }
}
