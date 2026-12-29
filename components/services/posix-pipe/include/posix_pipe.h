/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_POSIX_PIPE_H
#define OA_POSIX_PIPE_H

int posix_pipe_init(void);
long posix_pipe_create(long fds_ptr, long a1, long a2, long a3, long a4,
                       long a5);
int posix_pipe_is_fd(int fd);
int posix_pipe_is_open(int pid, int fd);
int posix_pipe_dup(int dst_pid, int src_pid, int src);
int posix_pipe_dup2(int pid, int src, int dst);
long posix_pipe_read(int pid, int fd, void *buf, unsigned long len);
long posix_pipe_write(int pid, int fd, const void *buf, unsigned long len);
long posix_pipe_block_read(int pid, int fd, long user_buf, unsigned long len);
long posix_pipe_block_write(int pid, int fd, const void *buf,
                            unsigned long len);
void posix_pipe_close(int pid, int fd);
void posix_pipe_cleanup(int pid);
void posix_pipe_cancel_wait(int pid);

#endif /* OA_POSIX_PIPE_H */
