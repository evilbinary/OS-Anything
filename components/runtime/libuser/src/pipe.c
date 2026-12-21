/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent in-process pipe support.  Pipe descriptors live in a
 * dedicated fd range (16..23) above the VFS fd table and are intercepted by
 * the libuser read/write/close entry points of every backend.
 */

#include "libuser.h"

#define OA_PIPE_MAX 4
#define OA_PIPE_SLOTS 8
#define OA_PIPE_BUF 512
#define OA_PIPE_FD_BASE 16

typedef struct {
    int used;
    int pipe;
    int write_end;
} oa_pipe_fd_t;

typedef struct {
    int used;
    int readers;
    int writers;
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned char buf[OA_PIPE_BUF];
} oa_pipe_t;

static oa_pipe_t g_oa_pipes[OA_PIPE_MAX];
static oa_pipe_fd_t g_oa_pipe_fds[OA_PIPE_SLOTS];

static int oa_pipe_slot(int fd) {
    int slot = fd - OA_PIPE_FD_BASE;
    if (slot < 0 || slot >= OA_PIPE_SLOTS || !g_oa_pipe_fds[slot].used) {
        return -1;
    }
    return slot;
}

int oa_pipe_is_fd(int fd) {
    return oa_pipe_slot(fd) >= 0;
}

long oa_pipe(int fds[2]) {
    if (!fds) {
        return -22;
    }
    int pipe = -1;
    for (int i = 0; i < OA_PIPE_MAX; i++) {
        if (!g_oa_pipes[i].used) {
            pipe = i;
            break;
        }
    }
    if (pipe < 0) {
        return -24;
    }
    int rslot = -1;
    int wslot = -1;
    for (int i = 0; i < OA_PIPE_SLOTS; i++) {
        if (g_oa_pipe_fds[i].used) {
            continue;
        }
        if (rslot < 0) {
            rslot = i;
        } else {
            wslot = i;
            break;
        }
    }
    if (rslot < 0 || wslot < 0) {
        return -24;
    }
    oa_pipe_t *p = &g_oa_pipes[pipe];
    p->used = 1;
    p->readers = 1;
    p->writers = 1;
    p->head = 0;
    p->tail = 0;
    p->count = 0;
    g_oa_pipe_fds[rslot].used = 1;
    g_oa_pipe_fds[rslot].pipe = pipe;
    g_oa_pipe_fds[rslot].write_end = 0;
    g_oa_pipe_fds[wslot].used = 1;
    g_oa_pipe_fds[wslot].pipe = pipe;
    g_oa_pipe_fds[wslot].write_end = 1;
    fds[0] = OA_PIPE_FD_BASE + rslot;
    fds[1] = OA_PIPE_FD_BASE + wslot;
    return 0;
}

long oa_pipe_close(int fd) {
    int slot = oa_pipe_slot(fd);
    if (slot < 0) {
        return -9;
    }
    oa_pipe_fd_t *entry = &g_oa_pipe_fds[slot];
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    if (entry->write_end) {
        if (p->writers > 0) {
            p->writers--;
        }
    } else if (p->readers > 0) {
        p->readers--;
    }
    entry->used = 0;
    if (p->readers == 0 && p->writers == 0) {
        p->used = 0;
    }
    return 0;
}

long oa_pipe_read(int fd, void *buf, unsigned long len) {
    int slot = oa_pipe_slot(fd);
    if (slot < 0 || !buf) {
        return -22;
    }
    oa_pipe_fd_t *entry = &g_oa_pipe_fds[slot];
    if (entry->write_end) {
        return -9;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    while (p->count == 0) {
        if (p->writers == 0) {
            return 0;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long n = len;
    if (n > p->count) {
        n = p->count;
    }
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        out[i] = p->buf[p->head];
        p->head = (p->head + 1U) % OA_PIPE_BUF;
        p->count--;
    }
    return (long)n;
}

long oa_pipe_write(int fd, const void *buf, unsigned long len) {
    int slot = oa_pipe_slot(fd);
    if (slot < 0 || !buf) {
        return -22;
    }
    oa_pipe_fd_t *entry = &g_oa_pipe_fds[slot];
    if (!entry->write_end) {
        return -9;
    }
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    if (p->readers == 0) {
        return -32;
    }
    if (len == 0) {
        return 0;
    }
    while (p->count >= OA_PIPE_BUF) {
        if (p->readers == 0) {
            return -32;
        }
        long rc = oa_sleep_ms(1);
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
    unsigned long space = OA_PIPE_BUF - p->count;
    unsigned long n = len < space ? len : space;
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        p->buf[p->tail] = in[i];
        p->tail = (p->tail + 1U) % OA_PIPE_BUF;
        p->count++;
    }
    return (long)n;
}


int oa_fd_poll(int fd) {
    int slot = oa_pipe_slot(fd);
    if (slot < 0) {
        return -1;
    }
    oa_pipe_fd_t *entry = &g_oa_pipe_fds[slot];
    oa_pipe_t *p = &g_oa_pipes[entry->pipe];
    int events = 0;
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
    return events;
}
