/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * VFS internal plumbing shared by the generic core and its filesystem
 * adapters.  This is not part of the public vfs.v1 API.
 */

#ifndef OA_VFS_INTERNAL_H
#define OA_VFS_INTERNAL_H

#include "vfs.h"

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
    int (*rename)(vfs_node_t *old_parent, const char *old_name,
                  vfs_node_t *new_parent, const char *new_name);
    long (*read)(vfs_node_t *node, unsigned long offset, void *buf,
                 unsigned long len);
    long (*write)(vfs_node_t *node, unsigned long offset, const void *buf,
                  unsigned long len);
    int (*truncate)(vfs_node_t *node, unsigned long size);
    int (*stat)(vfs_node_t *node, oa_vfs_stat_t *out);
    long (*readdir)(vfs_node_t *node, unsigned long index,
                    oa_vfs_dirent_t *out);
    int (*sync)(vfs_node_t *node);
    int (*chmod)(vfs_node_t *node, unsigned int mode);
    int (*chown)(vfs_node_t *node, int uid, int gid, int follow);
    /* Last open descriptor referencing this node has been closed. */
    int (*closed)(vfs_node_t *node);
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
    int (*mount)(int dev);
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
    int (*rename)(int old_parent, const char *old_name,
                  int new_parent, const char *new_name);
    long (*readdir)(int node, unsigned long index, oa_vfs_dirent_t *out);
    int (*stat)(int node, oa_vfs_stat_t *out);
    int (*sync)(int node);
    int (*chmod)(int node, unsigned int mode);
    int (*chown)(int node, int uid, int gid);
} vfs_fs_ops_t;

#define OA_VFS_FILE_MAX 1024

#define OA_VFS_FS_RAMFS 0
#define OA_VFS_FS_OAFS2 1
#define OA_VFS_FS_FAT32 2
#define OA_VFS_FS_EXT2 3

/* Attach an already mounted filesystem root at an absolute VFS path. */
int vfs_mount_node(const char *path, const vfs_node_t *root);

/* Resolve an absolute path to a node in the current VFS namespace. */
int vfs_resolve_node(const char *path, vfs_node_t *out);

/* Read from a resolved node without going through a pid/fd. */
long vfs_node_read(vfs_node_t *node, unsigned long offset, void *buf,
                   unsigned long len);

/* True while any process fd still references the same filesystem node. */
int vfs_node_has_open_refs(const vfs_node_t *node);

/* Create or truncate a ramfs file for boot-time configuration. */
int vfs_write_file(const char *path, const void *data, unsigned long len);

/* Persistent ramfs snapshot backend (OA-FS). */
int vfs_backend_store_init(void);
long vfs_backend_store_load(void *buf, unsigned long len);
int vfs_backend_store_save(const void *buf, unsigned long len);

/* Probe and mount all disk filesystems; returns 1 if the ramfs changed. */
int vfs_backend_mount_all(void);
int vfs_backend_mount_ready(void);

/* Page-cache reference accounting; allocation itself uses OA_IFACE_MEM. */
void vfs_page_retain(unsigned long pa);
void vfs_page_release(unsigned long pa);

#endif
