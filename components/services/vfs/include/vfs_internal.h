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

/* Create or truncate a ramfs file for boot-time configuration. */
int vfs_write_file(const char *path, const void *data, unsigned long len);

/* Persistent ramfs snapshot backend (OA-FS). */
int vfs_backend_store_init(void);
long vfs_backend_store_load(void *buf, unsigned long len);
int vfs_backend_store_save(const void *buf, unsigned long len);

/* Probe and mount all disk filesystems; returns 1 if the ramfs changed. */
int vfs_backend_mount_all(void);

/* Page-cache reference accounting; allocation itself uses OA_IFACE_MEM. */
void vfs_page_retain(unsigned long pa);
void vfs_page_release(unsigned long pa);

#endif
