/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#ifndef OA_VFS_H
#define OA_VFS_H

int vfs_init(void);
int vfs_open(const char *path, int flags);
long vfs_read(int fd, void *buf, unsigned long len);
long vfs_write(int fd, const void *buf, unsigned long len);
int vfs_close(int fd);

#endif
