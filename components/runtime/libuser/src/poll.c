/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent poll core.  Readiness for piped/socket descriptors
 * comes from the shared fd helpers, while regular files dispatch through
 * the active backend's oa_fstat().
 */

#include "libuser.h"

static unsigned int oa_fd_ready(int fd, unsigned int events) {
    if (fd < 0) {
        return 0;
    }
    int bits = oa_fd_poll(fd);
    if (bits >= 0) {
        unsigned int rev = 0;
        if ((events & OA_POLLIN) && (bits & OA_POLLIN)) {
            rev |= OA_POLLIN;
        }
        if ((events & OA_POLLOUT) && (bits & OA_POLLOUT)) {
            rev |= OA_POLLOUT;
        }
        if (bits & OA_POLLPRI) {
            rev |= OA_POLLPRI;
        }
        rev |= (unsigned int)bits & (OA_POLLHUP | OA_POLLERR | OA_POLLNVAL);
        return rev;
    }
    if (fd == 0) {
        return 0;
    }
    if (fd == 1 || fd == 2) {
        unsigned int rev = 0;
        if (events & OA_POLLOUT) {
            rev |= OA_POLLOUT;
        }
        if (events & OA_POLLIN) {
            rev |= OA_POLLIN;
        }
        return rev;
    }
    oa_stat_t st;
    if (oa_fstat(fd, &st) < 0) {
        return OA_POLLNVAL;
    }
    unsigned int rev = 0;
    if (events & OA_POLLIN) {
        rev |= OA_POLLIN;
    }
    if (events & OA_POLLOUT) {
        rev |= OA_POLLOUT;
    }
    return rev;
}

long oa_poll(oa_pollfd_t *fds, unsigned long nfds, long timeout_ms) {
    if (!fds && nfds > 0) {
        return -14;
    }
    long long start_ms = timeout_ms > 0 ? oa_clock_ms() : 0;
    long long elapsed = 0;
    for (;;) {
        if (oa_sig_remote_check() > 0) {
            return -4;
        }
        oa_fd_poll_update();
        long ready = 0;
        for (unsigned long i = 0; i < nfds; i++) {
            fds[i].revents = 0;
            if (fds[i].fd < 0) {
                continue;
            }
            unsigned int rev =
                oa_fd_ready(fds[i].fd, fds[i].events);
            fds[i].revents = rev;
            if (rev != 0) {
                ready++;
            }
        }
        if (ready > 0 || timeout_ms == 0) {
            return ready;
        }
        if (timeout_ms > 0) {
            long long now = oa_clock_ms();
            if (start_ms >= 0 && now >= start_ms) {
                elapsed = now - start_ms;
            }
            if (elapsed >= timeout_ms) {
                return 0;
            }
        }
        long step = 1;
        if (timeout_ms > 0 && timeout_ms - elapsed < step) {
            step = timeout_ms - elapsed;
        }
        long rc = oa_sleep_ms((unsigned long)step);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}
