/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * VFS OA-FS backend.
 */

#include "vfs.h"
#include "vfs_internal.h"
#include "block.h"
#include "oafs.h"
#include "oafs2.h"
#include "string.h"

static void fs_copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_VFS_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* OA-FS persistence area.  Only reuse a blank disk or an existing OAFS
 * snapshot: an MBR/FAT/ext2 disk belongs to another filesystem, and
 * formatting its sector 0 would destroy the partition table. */
int vfs_backend_store_init(void) {
    int dev = block_open(0);
    if (dev < 0) {
        return -2;
    }
    static unsigned char sector[512];
    if (block_read(dev, 0, 1, sector) != 0) {
        return -2;
    }
    static const char magic[8] = {'O', 'A', 'F', 'S', '0', '0', '0', '1'};
    int existing = 1;
    for (int i = 0; i < 8; i++) {
        if (sector[i] != (unsigned char)magic[i]) {
            existing = 0;
            break;
        }
    }
    if (!existing) {
        int blank = 1;
        for (int i = 0; i < 512; i++) {
            if (sector[i] != 0) {
                blank = 0;
                break;
            }
        }
        if (!blank) {
            return -2;
        }
    }
    return oafs_init(dev);
}

long vfs_backend_store_load(void *buf, unsigned long len) {
    return oafs_load(buf, len);
}

int vfs_backend_store_save(const void *buf, unsigned long len) {
    return oafs_save(buf, len);
}

/* OA-FS2 adapters. */
static int oafs2_fs_root(void) {
    return oafs2_lookup("/");
}

static int oafs2_fs_create_file(int parent, const char *name) {
    int ino = -1;
    int rc = oafs2_create_file(parent, name, &ino);
    return rc < 0 ? rc : ino;
}

static int oafs2_fs_mkdir(int parent, const char *name) {
    int ino = -1;
    int rc = oafs2_mkdir(parent, name, &ino);
    return rc < 0 ? rc : ino;
}

static long oafs2_fs_readdir(int node, unsigned long index,
                             oa_vfs_dirent_t *out) {
    oa_oafs2_dirent_t de;
    long rc = oafs2_readdir(node, index, &de);
    if (rc <= 0) {
        return rc;
    }
    out->type = de.type;
    fs_copy_name(out->name, de.name);
    return 1;
}

static int oafs2_fs_stat(int node, oa_vfs_stat_t *out) {
    oa_oafs2_stat_t st;
    if (oafs2_stat(node, &st) != 0) {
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

const vfs_fs_ops_t g_vfs_oafs2_ops = {
    .mount = oafs2_mount,
    .root = oafs2_fs_root,
    .lookup = oafs2_lookup,
    .lookup_parent = oafs2_lookup_parent,
    .read = oafs2_read,
    .write = oafs2_write,
    .truncate = oafs2_truncate,
    .create_file = oafs2_fs_create_file,
    .mkdir = oafs2_fs_mkdir,
    .unlink = oafs2_unlink,
    .rmdir = oafs2_rmdir,
    .readdir = oafs2_fs_readdir,
    .stat = oafs2_fs_stat,
};
