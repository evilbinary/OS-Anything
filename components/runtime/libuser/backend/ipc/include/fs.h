/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * fs.v1 function-call ABI.  The same functions may be provided by a direct
 * implementation or by a binding stub (for example IPC).
 */

#ifndef OA_FS_H
#define OA_FS_H

#define FS_TYPE_FILE 1
#define FS_TYPE_DIR 2
#define FS_TYPE_SYMLINK 3

#define FS_NAME_MAX 31
#define FS_PATH_MAX 63
#define FS_FD_FIRST 3

#define FS_SEEK_SET 0
#define FS_SEEK_CUR 1
#define FS_SEEK_END 2

#define FS_O_RDONLY 0
#define FS_O_WRONLY 1
#define FS_O_RDWR 2
#define FS_O_ACCMODE 3
#define FS_O_CREAT 64
#define FS_O_TRUNC 512
#define FS_O_APPEND 1024

#define FS_ENOENT (-2)
#define FS_EBADF (-9)
#define FS_EEXIST (-17)
#define FS_ENOTDIR (-20)
#define FS_EISDIR (-21)
#define FS_EINVAL (-22)
#define FS_ENOSPC (-28)
#define FS_ERANGE (-34)

typedef struct {
    int type;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
} fs_stat_t;

typedef struct {
    int type;
    char name[FS_NAME_MAX + 1];
} fs_dirent_t;

typedef struct {
    long (*open)(void *ctx, const char *path, int flags);
    long (*read)(void *ctx, int fd, void *buf, unsigned long len);
    long (*write)(void *ctx, int fd, const void *buf, unsigned long len);
    long (*lseek)(void *ctx, int fd, long offset, int whence);
    long (*close)(void *ctx, int fd);
    long (*stat)(void *ctx, const char *path, fs_stat_t *out);
    long (*readdir)(void *ctx, const char *path, unsigned long cursor,
                    fs_dirent_t *out);
    long (*mkdir)(void *ctx, const char *path);
    long (*unlink)(void *ctx, const char *path);
    long (*chdir)(void *ctx, const char *path);
    long (*getcwd)(void *ctx, char *buf, unsigned long len);
} fs_ops_t;

extern const fs_ops_t fs_ipc_ops;

long fs_open(const char *path, int flags);
long fs_read(int fd, void *buf, unsigned long len);
long fs_write_raw(int fd, const void *buf, unsigned long len);
long fs_write(int fd, const void *buf, unsigned long len);
long fs_lseek(int fd, long offset, int whence);
long fs_close(int fd);
long fs_stat(const char *path, fs_stat_t *out);
long fs_readdir(const char *path, unsigned long cursor, fs_dirent_t *out);
long fs_mkdir(const char *path);
long fs_unlink(const char *path);
long fs_chdir(const char *path);
long fs_getcwd(char *buf, unsigned long len);
long fs_rmdir(const char *path);
long fs_dup(int fd);
long fs_dup2(int oldfd, int newfd);
long fs_ftruncate(int fd, unsigned long len);
long fs_rename(const char *oldpath, const char *newpath);
long fs_symlink(const char *target, const char *linkpath);
long fs_link(const char *oldpath, const char *newpath);
long fs_readlink(const char *path, char *buf, unsigned long len);
long fs_lstat(const char *path, fs_stat_t *out);
long fs_chmod(const char *path, unsigned int mode);
long fs_fchmod(int fd, unsigned int mode);
long fs_chown(const char *path, int uid, int gid);
long fs_lchown(const char *path, int uid, int gid);
long fs_fchown(int fd, int uid, int gid);
long fs_fsync(int fd);
long fs_abs_path(const char *path, char *out, unsigned long max);

#endif
