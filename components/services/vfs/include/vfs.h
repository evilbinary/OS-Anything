/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_VFS_H
#define OA_VFS_H

typedef struct block_dev block_dev_t;

#define OA_VFS_TYPE_FILE 1
#define OA_VFS_TYPE_DIR 2

#define OA_VFS_NAME_MAX 31
#define OA_VFS_PATH_MAX 160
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

typedef struct {
    int type;
    unsigned long size;
} oa_vfs_stat_t;

typedef struct {
    int type;
    char name[OA_VFS_NAME_MAX + 1];
} oa_vfs_dirent_t;

typedef struct vfs_node vfs_node_t;
typedef struct vfs_node_ops vfs_node_ops_t;

/*
 * Generic node operations.  A VFS node is a handle: ops describes the
 * filesystem implementation, ctx points at its mount instance, id is the
 * filesystem-private node number and path is the path relative to that
 * filesystem's root (used by path-oriented disk filesystems).
 */
struct vfs_node_ops {
    int (*lookup)(vfs_node_t *dir, const char *name, vfs_node_t *out);
    int (*create)(vfs_node_t *dir, const char *name, int type,
                  vfs_node_t *out);
    int (*unlink)(vfs_node_t *dir, const char *name);
    int (*rmdir)(vfs_node_t *dir, const char *name);
    long (*read)(vfs_node_t *node, unsigned long offset, void *buf,
                 unsigned long len);
    long (*write)(vfs_node_t *node, unsigned long offset, const void *buf,
                  unsigned long len);
    int (*truncate)(vfs_node_t *node, unsigned long size);
    int (*stat)(vfs_node_t *node, oa_vfs_stat_t *out);
    long (*readdir)(vfs_node_t *node, unsigned long index,
                    oa_vfs_dirent_t *out);
};

struct vfs_node {
    const vfs_node_ops_t *ops;
    void *ctx;
    int fs;
    int id;
    int type;
    char path[OA_VFS_PATH_MAX];
};

/*
 * Disk filesystem adapter used by vfs.c.  Mounted filesystems expose their
 * root through vfs_node_ops_t; their external ext2, fat32 and oafs2 APIs
 * are wrapped behind this table by vfs_backends.c.
 */
typedef struct vfs_fs_ops {
    int (*mount)(block_dev_t *dev);
    int (*root)(void);
    int (*lookup)(const char *path);
    int (*lookup_parent)(const char *path, int *parent, char *name,
                         unsigned long len);
    long (*read)(int node, unsigned long offset, void *buf,
                 unsigned long len);
    long (*write)(int node, unsigned long offset, const void *buf,
                  unsigned long len);
    int (*truncate)(int node, unsigned long size);
    int (*create_file)(int parent, const char *name);
    int (*mkdir)(int parent, const char *name);
    int (*unlink)(int parent, const char *name);
    int (*rmdir)(int parent, const char *name);
    long (*readdir)(int node, unsigned long index, oa_vfs_dirent_t *out);
    int (*stat)(int node, oa_vfs_stat_t *out);
} vfs_fs_ops_t;

int vfs_init(void);
int vfs_open(int pid, const char *path, int flags);
long vfs_read(int pid, int fd, void *buf, unsigned long len);
long vfs_write(int pid, int fd, const void *buf, unsigned long len);
long vfs_seek(int pid, int fd, long offset, int whence);
unsigned long vfs_cache_get(int pid, int fd, unsigned long offset);
void vfs_cache_invalidate(int fs, int node);
int vfs_close(int pid, int fd);
int vfs_dup(int src_pid, int dst_pid, int fd);
int vfs_dup2(int pid, int src, int dst);
int vfs_fd_valid(int pid, int fd);
int vfs_copy_cwd(int src_pid, int dst_pid);
int vfs_process_cleanup(int pid);
long vfs_readdir(int pid, int fd, oa_vfs_dirent_t *out);
int vfs_mkdir(int pid, const char *path);
int vfs_unlink(int pid, const char *path);
int vfs_rmdir(int pid, const char *path);
int vfs_stat(int pid, const char *path, oa_vfs_stat_t *out);
int vfs_fstat(int pid, int fd, oa_vfs_stat_t *out);
int vfs_chdir(int pid, const char *path);
int vfs_getcwd(int pid, char *buf, unsigned long len);

#endif
