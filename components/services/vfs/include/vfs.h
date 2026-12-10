/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#ifndef OA_VFS_H
#define OA_VFS_H

#define OA_VFS_TYPE_FILE 1
#define OA_VFS_TYPE_DIR 2

#define OA_VFS_SEEK_SET 0
#define OA_VFS_SEEK_CUR 1
#define OA_VFS_SEEK_END 2

#define OA_VFS_O_RDONLY 0
#define OA_VFS_O_WRONLY 1
#define OA_VFS_O_RDWR 2
#define OA_VFS_O_ACCMODE 3
#define OA_VFS_O_CREAT 64
#define OA_VFS_O_EXCL 128
#define OA_VFS_O_TRUNC 512
#define OA_VFS_O_APPEND 1024

typedef struct {
    int type;
    unsigned long size;
} oa_vfs_stat_t;

int vfs_init(void);
int vfs_open(const char *path, int flags);
long vfs_read(int fd, void *buf, unsigned long len);
long vfs_write(int fd, const void *buf, unsigned long len);
long vfs_seek(int fd, long offset, int whence);
int vfs_close(int fd);
int vfs_mkdir(const char *path);
int vfs_unlink(const char *path);
int vfs_stat(const char *path, oa_vfs_stat_t *out);

#endif
