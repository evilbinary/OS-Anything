/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Disk filesystem adapters for the generic VFS core.  Each external oafs2,
 * fat32 and ext2 API is wrapped in a vfs_fs_ops_t table; mounted roots and
 * their children are exposed through the common vfs_node_ops_t interface.
 * This is also the only VFS translation unit that touches PMM pages (cache
 * reference accounting) and the OA-FS persistence area.
 */

#include "vfs.h"
#include "vfs_internal.h"
#include "oafs.h"
#include "oafs2.h"
#include "fat32.h"
#include "ext2.h"
#include "pmm.h"
#include "string.h"

typedef struct {
    const vfs_fs_ops_t *fs;
    int fs_id;
    int root;
    int used;
} vfs_mount_ctx_t;

static const vfs_node_ops_t g_disk_node_ops;

static int fs_text_len(const char *s) {
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void fs_copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_VFS_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int fs_join_path(const char *dir, const char *name, char *out,
                        unsigned long len) {
    unsigned long dlen = (unsigned long)fs_text_len(dir);
    unsigned long nlen = (unsigned long)fs_text_len(name);
    unsigned long pos = 0;
    if (dlen == 0 || (dlen == 1 && dir[0] == '/')) {
        if (len < 2) {
            return -36;
        }
        out[pos++] = '/';
    } else {
        if (dlen + 2 > len) {
            return -36;
        }
        memcpy(out, dir, dlen);
        pos = dlen;
        out[pos++] = '/';
    }
    if (pos + nlen + 1 > len) {
        return -36;
    }
    memcpy(out + pos, name, nlen + 1);
    return 0;
}

static int backend_fill(vfs_node_t *out, vfs_mount_ctx_t *ctx, int id,
                        const char *path) {
    if (!out || !ctx || !ctx->fs) {
        return -22;
    }
    oa_vfs_stat_t st;
    int rc = ctx->fs->stat(id, &st);
    if (rc < 0) {
        return rc;
    }
    unsigned long n = (unsigned long)fs_text_len(path);
    if (n + 1 > OA_VFS_PATH_MAX) {
        return -36;
    }
    memset(out, 0, sizeof(*out));
    out->ops = &g_disk_node_ops;
    out->ctx = ctx;
    out->fs = ctx->fs_id;
    out->id = id;
    out->type = st.type;
    memcpy(out->path, path, n + 1);
    return 0;
}

static int backend_lookup(vfs_node_t *dir, const char *name,
                          vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)dir->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    char path[OA_VFS_PATH_MAX];
    int rc = fs_join_path(dir->path, name, path, sizeof(path));
    if (rc < 0) {
        return rc;
    }
    int id = ctx->fs->lookup(path);
    if (id < 0) {
        return id;
    }
    return backend_fill(out, ctx, id, path);
}

static int backend_create(vfs_node_t *dir, const char *name, int type,
                          vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)dir->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    char path[OA_VFS_PATH_MAX];
    int rc = fs_join_path(dir->path, name, path, sizeof(path));
    if (rc < 0) {
        return rc;
    }
    int parent = -1;
    char leaf[64];
    rc = ctx->fs->lookup_parent(path, &parent, leaf, sizeof(leaf));
    if (rc < 0) {
        return rc;
    }
    int id;
    if (type == OA_VFS_TYPE_DIR) {
        id = ctx->fs->mkdir(parent, leaf);
    } else {
        id = ctx->fs->create_file(parent, leaf);
    }
    if (id < 0) {
        return id;
    }
    return backend_fill(out, ctx, id, path);
}

static int backend_remove(vfs_node_t *dir, const char *name, int directory) {
    if (!dir || !name || !name[0]) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)dir->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    char path[OA_VFS_PATH_MAX];
    int rc = fs_join_path(dir->path, name, path, sizeof(path));
    if (rc < 0) {
        return rc;
    }
    int parent = -1;
    char leaf[64];
    rc = ctx->fs->lookup_parent(path, &parent, leaf, sizeof(leaf));
    if (rc < 0) {
        return rc;
    }
    return directory ? ctx->fs->rmdir(parent, leaf)
                     : ctx->fs->unlink(parent, leaf);
}

static int backend_unlink(vfs_node_t *dir, const char *name) {
    return backend_remove(dir, name, 0);
}

static int backend_rmdir(vfs_node_t *dir, const char *name) {
    return backend_remove(dir, name, 1);
}

static long backend_read(vfs_node_t *node, unsigned long offset, void *buf,
                         unsigned long len) {
    if (!node || node->type == OA_VFS_TYPE_DIR) {
        return -21;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    return ctx->fs->read(node->id, offset, buf, len);
}

static long backend_write(vfs_node_t *node, unsigned long offset,
                          const void *buf, unsigned long len) {
    if (!node || node->type == OA_VFS_TYPE_DIR) {
        return -21;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    return ctx->fs->write(node->id, offset, buf, len);
}

static int backend_truncate(vfs_node_t *node, unsigned long size) {
    if (!node || node->type == OA_VFS_TYPE_DIR) {
        return -21;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    return ctx->fs->truncate(node->id, size);
}

static int backend_stat(vfs_node_t *node, oa_vfs_stat_t *out) {
    if (!node || !out) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    return ctx->fs->stat(node->id, out);
}

static long backend_readdir(vfs_node_t *node, unsigned long index,
                            oa_vfs_dirent_t *out) {
    if (!node || !out) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs) {
        return -22;
    }
    return ctx->fs->readdir(node->id, index, out);
}

static const vfs_node_ops_t g_disk_node_ops = {
    .lookup = backend_lookup,
    .create = backend_create,
    .unlink = backend_unlink,
    .rmdir = backend_rmdir,
    .read = backend_read,
    .write = backend_write,
    .truncate = backend_truncate,
    .stat = backend_stat,
    .readdir = backend_readdir,
};

/* OA-FS persistence area. */
int vfs_backend_store_init(void) {
    return oafs_init();
}

long vfs_backend_store_load(void *buf, unsigned long len) {
    return oafs_load(buf, len);
}

int vfs_backend_store_save(const void *buf, unsigned long len) {
    return oafs_save(buf, len);
}

void vfs_page_retain(unsigned long pa) {
    pmm_retain_page(pa);
}

void vfs_page_release(unsigned long pa) {
    pmm_release_page(pa);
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
    return 0;
}

static const vfs_fs_ops_t g_oafs2_fs_ops = {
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
    return 0;
}

static const vfs_fs_ops_t g_fat32_fs_ops = {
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
    .readdir = fat32_fs_readdir,
    .stat = fat32_fs_stat,
};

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
    return 0;
}

static const vfs_fs_ops_t g_ext2_fs_ops = {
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
};

static vfs_mount_ctx_t g_oafs2_mount;
static vfs_mount_ctx_t g_fat32_mount;
static vfs_mount_ctx_t g_ext2_mount;

static int backend_mount_one(const char *path, const vfs_fs_ops_t *fs,
                             int fs_id, vfs_mount_ctx_t *ctx) {
    if (!path || !fs || !ctx || ctx->used) {
        return 0;
    }
    if (!fs->mount || fs->mount() != 0) {
        return 0;
    }
    int root = fs->root ? fs->root() : -1;
    if (root < 0) {
        return 0;
    }
    ctx->fs = fs;
    ctx->fs_id = fs_id;
    ctx->root = root;
    ctx->used = 1;

    vfs_node_t node;
    int rc = backend_fill(&node, ctx, root, "/");
    if (rc < 0) {
        ctx->used = 0;
        return 0;
    }
    rc = vfs_mount_node(path, &node);
    if (rc < 0) {
        ctx->used = 0;
        return 0;
    }
    return rc > 0 ? 1 : 0;
}

int vfs_backend_mount_all(void) {
    int changed = 0;
    changed |= backend_mount_one("/mnt", &g_oafs2_fs_ops,
                                 OA_VFS_FS_OAFS2, &g_oafs2_mount);
    changed |= backend_mount_one("/fat", &g_fat32_fs_ops, OA_VFS_FS_FAT32,
                                 &g_fat32_mount);
    changed |= backend_mount_one("/ext2", &g_ext2_fs_ops, OA_VFS_FS_EXT2,
                                 &g_ext2_mount);
    return changed ? 1 : 0;
}
