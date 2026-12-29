/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Internal POSIX per-process state and scheduler glue shared by the
 * posix-* category components.  Not a user ABI.
 */

#ifndef OA_POSIX_CORE_H
#define OA_POSIX_CORE_H

#include "aspace.h"

#define OA_POSIX_PIPE_MAX 4
#define OA_POSIX_PIPE_FD_BASE 20
#define OA_POSIX_PIPE_SLOTS 8
#define OA_POSIX_PIPE_BUF 512
#define OA_MAP_SHARED 1
#define OA_POSIX_MMAP_META_MAX 4
#define OA_POSIX_PID_BUCKETS 64

typedef struct {
    int used;
    int readers;
    int writers;
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned char buf[OA_POSIX_PIPE_BUF];
} oa_posix_pipe_t;

typedef struct {
    int used;
    int pipe;
    int write_end;
} oa_posix_pipe_fd_t;

typedef struct {
    int used;
    unsigned long va;
    unsigned long size;
    unsigned long off;
    unsigned long fsize;
    int fd;
    int writable;
    int demand;
} oa_posix_mmap_meta_t;

typedef struct {
    int used;
    int op;
    int pipe;
    int fd;
    long user_buf;
    unsigned long len;
    unsigned char data[128];
} oa_posix_pipe_wait_t;

typedef struct oa_posix_proc {
    int pid;
    oa_posix_pipe_fd_t pipe_fds[OA_POSIX_PIPE_SLOTS];
    unsigned long sig_handlers[32];
    unsigned int sig_pending;
    unsigned int sig_blocked;
    oa_posix_mmap_meta_t mmap_meta[OA_POSIX_MMAP_META_MAX];
    int redirect[3];
    oa_posix_pipe_wait_t pipe_wait;
    struct oa_posix_proc *next;
} oa_posix_proc_t;

#define POSIX_PROC(pid) (posix_core_state((pid), 1))
#define P_PIPE_FDS(pid) (POSIX_PROC(pid)->pipe_fds)
#define P_SIG_HANDLERS(pid) (POSIX_PROC(pid)->sig_handlers)
#define P_SIG_PENDING(pid) (POSIX_PROC(pid)->sig_pending)
#define P_SIG_BLOCKED(pid) (POSIX_PROC(pid)->sig_blocked)
#define P_MMAP_META(pid) (POSIX_PROC(pid)->mmap_meta)
#define P_REDIRECT(pid) (POSIX_PROC(pid)->redirect)
#define P_PIPE_WAIT(pid) (POSIX_PROC(pid)->pipe_wait)

int posix_core_init(void);
oa_posix_proc_t *posix_core_state(int pid, int create);
int posix_core_pid_valid(int pid);
int posix_core_copy_path(char *dst, unsigned long size, long ptr);
void posix_core_set_idle_space(oa_aspace_t space);
int posix_core_pick_next(int current);
void posix_core_idle_release(oa_aspace_t old_space) __attribute__((noreturn));

void posix_core_set_signal_hook(void (*deliver)(unsigned long *frame));
void posix_core_deliver_signal(unsigned long *frame);
void posix_core_switch_frame(void *frame);
void posix_core_set_exit_hook(void (*exit_fn)(int status, const char *reason));
void posix_core_terminate(int status, const char *reason);
void posix_core_set_cleanup_hook(void (*cleanup)(int pid));
void posix_core_cleanup_process(int pid);

#endif /* OA_POSIX_CORE_H */
