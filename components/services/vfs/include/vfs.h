/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_VFS_H
#define OA_VFS_H

#define OA_VFS_TYPE_FILE 1
#define OA_VFS_TYPE_DIR 2
#define OA_VFS_TYPE_SYMLINK 3

#define OA_VFS_NAME_MAX 255
#define OA_VFS_PATH_MAX 320
#define OA_VFS_FD_FIRST 3
#define OA_VFS_MAX_FDS 16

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

/* Permission bits: rwx owner/other; group is not implemented in phase 1. */
#define OA_VFS_PERM_EXEC 1U
#define OA_VFS_PERM_WRITE 2U
#define OA_VFS_PERM_READ 4U
#define OA_VFS_PERM_RWX 7U

typedef struct {
    int type;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    unsigned long ino;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_vfs_stat_t;

/*
 * Set/query the trusted caller uid used by DAC checks.  IPC services call
 * vfs_set_caller_uid(msg->uid) before dispatch; direct/kernel callers default
 * to root (uid 0).  vfs_perm returns 0 when allowed, -13 (-EACCES) if denied.
 */
void vfs_set_caller_uid(unsigned int uid);
unsigned int vfs_caller_uid(void);
int vfs_perm(unsigned int caller_uid, const oa_vfs_stat_t *st,
             unsigned int want);

typedef struct {
    int type;
    char name[OA_VFS_NAME_MAX + 1];
} oa_vfs_dirent_t;

int vfs_init(void);
/* Retry the configured root mount until it succeeds; safe to call repeatedly. */
int vfs_mount_retry(void);
int vfs_mount_ready(void);
int vfs_open(int pid, const char *path, int flags);
int vfs_open_mode(int pid, const char *path, int flags, unsigned int mode);
long vfs_read(int pid, int fd, void *buf, unsigned long len);
long vfs_write(int pid, int fd, const void *buf, unsigned long len);
long vfs_seek(int pid, int fd, long offset, int whence);
unsigned long vfs_cache_get(int pid, int fd, unsigned long offset);
void vfs_cache_invalidate(int fs, int node);
int vfs_fd_flags(int pid, int fd, int *out_flags);
int vfs_close(int pid, int fd);
int vfs_dup(int src_pid, int dst_pid, int fd);
int vfs_dup2(int pid, int src, int dst);
int vfs_fd_valid(int pid, int fd);
int vfs_copy_cwd(int src_pid, int dst_pid);
int vfs_clone_process(int src_pid, int dst_pid);
int vfs_process_cleanup(int pid);
long vfs_readdir(int pid, int fd, oa_vfs_dirent_t *out);
int vfs_mkdir(int pid, const char *path);
int vfs_unlink(int pid, const char *path);
int vfs_rmdir(int pid, const char *path);
int vfs_stat(int pid, const char *path, oa_vfs_stat_t *out);
int vfs_fstat(int pid, int fd, oa_vfs_stat_t *out);
int vfs_ftruncate(int pid, int fd, unsigned long size);
int vfs_fsync(int pid, int fd);
int vfs_rename(int pid, const char *oldpath, const char *newpath);
int vfs_symlink(int pid, const char *target, const char *linkpath);
int vfs_link(int pid, const char *oldpath, const char *newpath);
int vfs_readlink(int pid, const char *path, char *buf, unsigned long len);
int vfs_lstat(int pid, const char *path, oa_vfs_stat_t *out);
int vfs_chmod(int pid, const char *path, unsigned int mode);
int vfs_fchmod(int pid, int fd, unsigned int mode);
int vfs_chown(int pid, const char *path, int uid, int gid);
int vfs_lchown(int pid, const char *path, int uid, int gid);
int vfs_fchown(int pid, int fd, int uid, int gid);
int vfs_chdir(int pid, const char *path);
int vfs_getcwd(int pid, char *buf, unsigned long len);

#endif
