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
#include "ext2.h"

#include "string.h"

static void fs_copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_VFS_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* ext2 adapters. */
static int ext2_fs_root(void) {
    return ext2_lookup("/");
}

static long ext2_fs_readdir(int node, unsigned long index,
                            oa_vfs_dirent_t *out) {
    oa_ext2_dirent_t de;
    long rc = ext2_readdir(node, index, &de);
    if (rc <= 0) {
        return rc;
    }
    out->type = de.type;
    fs_copy_name(out->name, de.name);
    return 1;
}

static int ext2_fs_stat(int node, oa_vfs_stat_t *out) {
    oa_ext2_stat_t st;
    if (ext2_stat(node, &st) != 0) {
        return -5;
    }
    out->type = st.type;
    out->size = st.size;
    out->mode = st.mode & 07777U;
    out->uid = st.uid;
    out->gid = st.gid;
    out->atime = st.atime;
    out->mtime = st.mtime;
    out->ctime = st.ctime;
    return 0;
}

static int ext2_fs_chmod(int node, unsigned int mode) {
    return ext2_chmod(node, mode);
}

static int ext2_fs_chown(int node, int uid, int gid) {
    return ext2_chown(node, uid, gid);
}

const vfs_fs_ops_t g_vfs_ext2_ops = {
    .mount = ext2_mount,
    .root = ext2_fs_root,
    .lookup = ext2_lookup,
    .lookup_parent = ext2_lookup_parent,
    .read = ext2_read,
    .write = ext2_write,
    .truncate = ext2_truncate,
    .create_file = ext2_create_file,
    .mkdir = ext2_mkdir,
    .unlink = ext2_unlink,
    .rmdir = ext2_rmdir,
    .readdir = ext2_fs_readdir,
    .stat = ext2_fs_stat,
    .chmod = ext2_fs_chmod,
    .chown = ext2_fs_chown,
};
