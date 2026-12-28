/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "posix_pipe.h"
#include "posix_core.h"
#include "process.h"
#include "aspace.h"
#include "usercopy.h"

static oa_posix_pipe_t g_pipes[OA_POSIX_PIPE_MAX];

int posix_pipe_init(void) {
    for (int i = 0; i < OA_POSIX_PIPE_MAX; i++) {
        g_pipes[i].used = 0;
    }
    return 0;
}


static int pipe_fd_slot(int fd) {
    int slot = fd - OA_POSIX_PIPE_FD_BASE;
    return (slot >= 0 && slot < OA_POSIX_PIPE_SLOTS) ? slot : -1;
}

int posix_pipe_is_fd(int fd) {
    return pipe_fd_slot(fd) >= 0;
}

int posix_pipe_is_open(int pid, int fd) {
    int slot = pipe_fd_slot(fd);
    return posix_core_pid_valid(pid) && slot >= 0 &&
           P_PIPE_FDS(pid)[slot].used;
}

static int pipe_alloc_fd(int pid, int pipe, int write_end) {
    if (!posix_core_pid_valid(pid) || pipe < 0 || pipe >= OA_POSIX_PIPE_MAX) {
        return -22;
    }
    for (int slot = 0; slot < OA_POSIX_PIPE_SLOTS; slot++) {
        if (!P_PIPE_FDS(pid)[slot].used) {
            P_PIPE_FDS(pid)[slot].used = 1;
            P_PIPE_FDS(pid)[slot].pipe = pipe;
            P_PIPE_FDS(pid)[slot].write_end = write_end;
            return OA_POSIX_PIPE_FD_BASE + slot;
        }
    }
    return -24;
}

int posix_pipe_dup(int dst_pid, int src_pid, int src) {
    int slot = pipe_fd_slot(src);
    if (!posix_core_pid_valid(dst_pid) || !posix_core_pid_valid(src_pid) ||
        slot < 0 || !P_PIPE_FDS(src_pid)[slot].used) {
        return -22;
    }
    oa_posix_pipe_fd_t *fd = &P_PIPE_FDS(src_pid)[slot];
    int out = pipe_alloc_fd(dst_pid, fd->pipe, fd->write_end);
    if (out < 0) {
        return out;
    }
    if (fd->write_end) {
        g_pipes[fd->pipe].writers++;
    } else {
        g_pipes[fd->pipe].readers++;
    }
    return out;
}

int posix_pipe_dup2(int pid, int src, int dst) {
    int sslot = pipe_fd_slot(src);
    int dslot = pipe_fd_slot(dst);
    if (!posix_core_pid_valid(pid) || sslot < 0 || dslot < 0 ||
        !P_PIPE_FDS(pid)[sslot].used) {
        return -9;
    }
    if (sslot == dslot) {
        return dst;
    }
    oa_posix_pipe_fd_t saved = P_PIPE_FDS(pid)[sslot];
    if (P_PIPE_FDS(pid)[dslot].used) {
        posix_pipe_close(pid, dst);
    }
    P_PIPE_FDS(pid)[dslot] = saved;
    if (saved.write_end) {
        g_pipes[saved.pipe].writers++;
    } else {
        g_pipes[saved.pipe].readers++;
    }
    return dst;
}

static long pipe_block_current(void) {
    int current = process_current();
    if (process_block(current, 0) != 0) {
        return -22;
    }
    int next = posix_core_pick_next(current);
    if (next > 0) {
        void *next_frame = process_switch_to(next);
        posix_core_switch_frame(next_frame);
        return 0;
    }
    posix_core_idle_release(0);
    return 0;
}

static void pipe_service_readers(int pipe_index) {
    oa_posix_pipe_t *pipe = &g_pipes[pipe_index];
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_posix_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
        if (!wait->used || wait->op != 0 || wait->pipe != pipe_index) {
            continue;
        }
        unsigned long n = 0;
        if (pipe->count > 0) {
            n = wait->len;
            if (n > pipe->count) {
                n = pipe->count;
            }
        } else if (pipe->writers > 0) {
            continue;
        }
        unsigned char temp[128];
        for (unsigned long i = 0; i < n; i++) {
            temp[i] = pipe->buf[pipe->head];
            pipe->head = (pipe->head + 1) % OA_POSIX_PIPE_BUF;
            pipe->count--;
        }
        long result = (long)n;
        if (n > 0) {
            oa_aspace_t prev = aspace_current();
            oa_aspace_t space = process_aspace(pid);
            if (!space || aspace_switch(space) != 0 ||
                copy_to_user((void *)wait->user_buf, temp, n) != 0) {
                result = -14;
            }
            if (space) {
                aspace_switch(prev);
            }
        }
        process_set_result(pid, (unsigned long)result);
        wait->used = 0;
        process_wake(pid);
    }
}

static void pipe_service_writers(int pipe_index) {
    oa_posix_pipe_t *pipe = &g_pipes[pipe_index];
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_posix_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
        if (!wait->used || wait->op != 1 || wait->pipe != pipe_index) {
            continue;
        }
        long result = 0;
        if (pipe->readers == 0) {
            result = -32;
        } else {
            unsigned long space = OA_POSIX_PIPE_BUF - pipe->count;
            if (space < wait->len) {
                continue;
            }
            for (unsigned long i = 0; i < wait->len; i++) {
                pipe->buf[pipe->tail] = wait->data[i];
                pipe->tail = (pipe->tail + 1) % OA_POSIX_PIPE_BUF;
                pipe->count++;
            }
            result = (long)wait->len;
        }
        process_set_result(pid, (unsigned long)result);
        wait->used = 0;
        process_wake(pid);
    }
}

void posix_pipe_close(int pid, int fd) {
    int slot = pipe_fd_slot(fd);
    if (!posix_core_pid_valid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used) {
        return;
    }
    oa_posix_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    oa_posix_pipe_t *pipe = &g_pipes[entry->pipe];
    int pipe_index = entry->pipe;
    if (entry->write_end) {
        if (pipe->writers > 0) {
            pipe->writers--;
        }
    } else if (pipe->readers > 0) {
        pipe->readers--;
    }
    entry->used = 0;
    if (pipe->writers == 0) {
        pipe_service_readers(pipe_index);
    }
    if (pipe->readers == 0) {
        pipe_service_writers(pipe_index);
    }
    if (pipe->readers == 0 && pipe->writers == 0) {
        pipe->used = 0;
    }
}

long posix_pipe_read(int pid, int fd, void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!posix_core_pid_valid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        !buf || len == 0) {
        return -22;
    }
    oa_posix_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    if (entry->write_end) {
        return -9;
    }
    oa_posix_pipe_t *pipe = &g_pipes[entry->pipe];
    if (pipe->count == 0) {
        return pipe->writers > 0 ? -11 : 0;
    }
    unsigned long n = len;
    if (n > pipe->count) {
        n = pipe->count;
    }
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        out[i] = pipe->buf[pipe->head];
        pipe->head = (pipe->head + 1) % OA_POSIX_PIPE_BUF;
        pipe->count--;
    }
    pipe_service_writers(entry->pipe);
    return (long)n;
}

long posix_pipe_write(int pid, int fd, const void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!posix_core_pid_valid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        !buf || len == 0) {
        return -22;
    }
    oa_posix_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    if (!entry->write_end) {
        return -9;
    }
    oa_posix_pipe_t *pipe = &g_pipes[entry->pipe];
    if (pipe->readers == 0) {
        return -32;
    }
    unsigned long space = OA_POSIX_PIPE_BUF - pipe->count;
    if (space == 0) {
        return -11;
    }
    unsigned long n = len;
    if (n > space) {
        n = space;
    }
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        pipe->buf[pipe->tail] = in[i];
        pipe->tail = (pipe->tail + 1) % OA_POSIX_PIPE_BUF;
        pipe->count++;
    }
    pipe_service_readers(entry->pipe);
    return (long)n;
}

long posix_pipe_block_read(int pid, int fd, long user_buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!posix_core_pid_valid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        P_PIPE_WAIT(pid).used) {
        return -22;
    }
    oa_posix_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
    wait->used = 1;
    wait->op = 0;
    wait->pipe = P_PIPE_FDS(pid)[slot].pipe;
    wait->fd = fd;
    wait->user_buf = user_buf;
    wait->len = len;
    long rc = pipe_block_current();
    if (rc < 0) {
        wait->used = 0;
    }
    return rc;
}

long posix_pipe_block_write(int pid, int fd, const void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!posix_core_pid_valid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        P_PIPE_WAIT(pid).used || len > sizeof(P_PIPE_WAIT(pid).data)) {
        return -22;
    }
    oa_posix_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
    wait->used = 1;
    wait->op = 1;
    wait->pipe = P_PIPE_FDS(pid)[slot].pipe;
    wait->fd = fd;
    wait->len = len;
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        wait->data[i] = in[i];
    }
    long rc = pipe_block_current();
    if (rc < 0) {
        wait->used = 0;
    }
    return rc;
}

void posix_pipe_cleanup(int pid) {
    if (!posix_core_pid_valid(pid)) {
        return;
    }
    P_PIPE_WAIT(pid).used = 0;
    for (int slot = 0; slot < OA_POSIX_PIPE_SLOTS; slot++) {
        if (P_PIPE_FDS(pid)[slot].used) {
            posix_pipe_close(pid, OA_POSIX_PIPE_FD_BASE + slot);
        }
    }
}

void posix_pipe_cancel_wait(int pid) {
    if (posix_core_pid_valid(pid)) {
        P_PIPE_WAIT(pid).used = 0;
    }
}

long posix_pipe_create(long fds_ptr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid) || !fds_ptr) {
        return -22;
    }
    int index = -1;
    for (int i = 0; i < OA_POSIX_PIPE_MAX; i++) {
        if (!g_pipes[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        return -24;
    }
    oa_posix_pipe_t *pipe = &g_pipes[index];
    pipe->used = 1;
    pipe->readers = 1;
    pipe->writers = 1;
    pipe->head = 0;
    pipe->tail = 0;
    pipe->count = 0;
    int read_fd = pipe_alloc_fd(pid, index, 0);
    int write_fd = pipe_alloc_fd(pid, index, 1);
    if (read_fd < 0 || write_fd < 0) {
        if (read_fd >= 0) {
            posix_pipe_close(pid, read_fd);
        }
        if (write_fd >= 0) {
            posix_pipe_close(pid, write_fd);
        }
        pipe->used = 0;
        return -24;
    }
    int fds[2] = {read_fd, write_fd};
    if (copy_to_user((void *)fds_ptr, fds, sizeof(fds)) != 0) {
        posix_pipe_close(pid, read_fd);
        posix_pipe_close(pid, write_fd);
        pipe->used = 0;
        return -14;
    }
    return 0;
}