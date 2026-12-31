/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * VFS disk filesystem adapter.
 */

#include "vfs.h"
#include "vfs_internal.h"
#include "fat32.h"

#include "string.h"

static void fs_copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_VFS_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* FAT32 adapters. */
static int fat32_fs_root(void) {
    return fat32_lookup("/");
}

static long fat32_fs_readdir(int node, unsigned long index,
                             oa_vfs_dirent_t *out) {
    oa_fat32_dirent_t de;
    long rc = fat32_readdir(node, index, &de);
    if (rc <= 0) {
        return rc;
    }
    out->type = de.type;
    fs_copy_name(out->name, de.name);
    return 1;
}

static int fat32_fs_stat(int node, oa_vfs_stat_t *out) {
    oa_fat32_stat_t st;
    if (fat32_stat(node, &st) != 0) {
        return -5;
    }
    out->type = st.type;
    out->size = st.size;
    out->mode = st.type == OA_VFS_TYPE_DIR ? 0755U : 0644U;
    out->uid = 0;
    out->gid = 0;
    out->atime = st.atime;
    out->mtime = st.mtime;
    out->ctime = st.ctime;
    return 0;
}

static int fat32_fs_sync(int node) {
    return fat32_sync(node);
}

const vfs_fs_ops_t g_vfs_fat32_ops = {
    .mount = fat32_mount,
    .root = fat32_fs_root,
    .lookup = fat32_lookup,
    .lookup_parent = fat32_lookup_parent,
    .read = fat32_read,
    .write = fat32_write,
    .truncate = fat32_truncate,
    .create_file = fat32_create_file,
    .mkdir = fat32_mkdir,
    .unlink = fat32_unlink,
    .rmdir = fat32_rmdir,
    .rename = fat32_rename,
    .readdir = fat32_fs_readdir,
    .stat = fat32_fs_stat,
    .sync = fat32_fs_sync,
};
