/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * musl poll/select/epoll translation over the libuser oa_poll() API.
 * This file only maps POSIX ABI structures and epoll bookkeeping; all
 * descriptor readiness and waiting live in libuser.
 */

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "libuser.h"

int poll(struct pollfd *fds, nfds_t nfds, int timeout) {
    if (!fds && nfds > 0) {
        errno = EFAULT;
        return -1;
    }
    if (nfds > 256) {
        errno = EINVAL;
        return -1;
    }
    oa_pollfd_t ofds[256];
    for (nfds_t i = 0; i < nfds; i++) {
        ofds[i].fd = fds[i].fd;
        ofds[i].events = (unsigned int)(unsigned short)fds[i].events;
        ofds[i].revents = 0;
    }
    long rc = oa_poll(ofds, (unsigned long)nfds, timeout);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    int ready = 0;
    for (nfds_t i = 0; i < nfds; i++) {
        fds[i].revents = (short)ofds[i].revents;
        if (fds[i].revents != 0 && fds[i].fd >= 0) {
            ready++;
        }
    }
    return ready;
}

int ppoll(struct pollfd *fds, nfds_t nfds,
          const struct timespec *tmo_p, const sigset_t *sigmask) {
    (void)sigmask;
    int timeout = -1;
    if (tmo_p) {
        if (tmo_p->tv_sec < 0 || tmo_p->tv_nsec < 0 ||
            tmo_p->tv_nsec >= 1000000000L) {
            errno = EINVAL;
            return -1;
        }
        long long ms = (long long)tmo_p->tv_sec * 1000LL +
                       (tmo_p->tv_nsec + 999999L) / 1000000L;
        if (ms > 0x7fffffffLL) {
            ms = 0x7fffffffLL;
        }
        timeout = (int)ms;
    }
    return poll(fds, nfds, timeout);
}

int select(int nfds, fd_set *readfds, fd_set *writefds,
           fd_set *exceptfds, struct timeval *timeout) {
    if (nfds < 0 || nfds > FD_SETSIZE) {
        errno = EINVAL;
        return -1;
    }
    struct pollfd pfds[FD_SETSIZE];
    nfds_t count = 0;
    for (int fd = 0; fd < nfds; fd++) {
        short events = 0;
        if (readfds && FD_ISSET(fd, readfds)) {
            events |= POLLIN;
        }
        if (writefds && FD_ISSET(fd, writefds)) {
            events |= POLLOUT;
        }
        if (exceptfds && FD_ISSET(fd, exceptfds)) {
            events |= POLLPRI;
        }
        if (!events) {
            continue;
        }
        pfds[count].fd = fd;
        pfds[count].events = events;
        pfds[count].revents = 0;
        count++;
    }
    int timeout_ms = -1;
    if (timeout) {
        if (timeout->tv_sec < 0 || timeout->tv_usec < 0) {
            errno = EINVAL;
            return -1;
        }
        long long ms = (long long)timeout->tv_sec * 1000LL +
                       (timeout->tv_usec + 999) / 1000;
        if (ms > 0x7fffffffLL) {
            ms = 0x7fffffffLL;
        }
        timeout_ms = (int)ms;
    }
    int ready = poll(pfds, count, timeout_ms);
    if (ready < 0) {
        return -1;
    }
    if (readfds) {
        FD_ZERO(readfds);
    }
    if (writefds) {
        FD_ZERO(writefds);
    }
    if (exceptfds) {
        FD_ZERO(exceptfds);
    }
    int bits = 0;
    for (nfds_t i = 0; i < count; i++) {
        short rev = pfds[i].revents;
        int fd = pfds[i].fd;
        if ((rev & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) && readfds) {
            FD_SET(fd, readfds);
            bits++;
        }
        if ((rev & (POLLOUT | POLLERR | POLLNVAL)) && writefds) {
            FD_SET(fd, writefds);
            bits++;
        }
        if ((rev & (POLLPRI | POLLERR | POLLNVAL)) && exceptfds) {
            FD_SET(fd, exceptfds);
            bits++;
        }
    }
    return bits;
}

int pselect(int nfds, fd_set *readfds, fd_set *writefds,
            fd_set *exceptfds, const struct timespec *timeout,
            const sigset_t *sigmask) {
    (void)sigmask;
    struct timeval tv;
    struct timeval *tvp = 0;
    if (timeout) {
        if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 ||
            timeout->tv_nsec >= 1000000000L) {
            errno = EINVAL;
            return -1;
        }
        tv.tv_sec = (time_t)timeout->tv_sec;
        tv.tv_usec = (suseconds_t)((timeout->tv_nsec + 999) / 1000);
        tvp = &tv;
    }
    return select(nfds, readfds, writefds, exceptfds, tvp);
}

static int oa_err(long rc) {
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return (int)rc;
}

int epoll_create1(int flags) {
    if (flags & ~EPOLL_CLOEXEC) {
        errno = EINVAL;
        return -1;
    }
    return oa_err(oa_epoll_create1(flags));
}

int epoll_create(int size) {
    if (size <= 0) {
        errno = EINVAL;
        return -1;
    }
    return epoll_create1(0);
}

int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event) {
    int oaop = -1;
    if (op == EPOLL_CTL_ADD) {
        oaop = OA_EPOLL_CTL_ADD;
    } else if (op == EPOLL_CTL_DEL) {
        oaop = OA_EPOLL_CTL_DEL;
    } else if (op == EPOLL_CTL_MOD) {
        oaop = OA_EPOLL_CTL_MOD;
    } else {
        errno = EINVAL;
        return -1;
    }
    oa_epoll_event_t ev;
    oa_epoll_event_t *evp = NULL;
    if (event) {
        memset(&ev, 0, sizeof(ev));
        ev.events = event->events;
        memcpy(&ev.data, &event->data, sizeof(event->data));
        evp = &ev;
    }
    return oa_err(oa_epoll_ctl(epfd, oaop, fd, evp));
}

int epoll_wait(int epfd, struct epoll_event *events, int maxevents,
               int timeout) {
    if (!events && maxevents > 0) {
        errno = EINVAL;
        return -1;
    }
    oa_epoll_event_t out[8];
    int cap = maxevents < 8 ? maxevents : 8;
    if (cap <= 0) {
        errno = EINVAL;
        return -1;
    }
    long rc = oa_epoll_wait(epfd, out, cap, timeout);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    for (long i = 0; i < rc; i++) {
        events[i].events = out[i].events;
        memset(&events[i].data, 0, sizeof(events[i].data));
        memcpy(&events[i].data, &out[i].data, sizeof(events[i].data));
    }
    return (int)rc;
}

int epoll_pwait(int epfd, struct epoll_event *events, int maxevents,
                int timeout, const sigset_t *sigmask) {
    (void)sigmask;
    return epoll_wait(epfd, events, maxevents, timeout);
}
