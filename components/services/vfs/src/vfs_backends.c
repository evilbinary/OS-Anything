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
#include "block.h"
#include "string.h"

typedef struct {
    const vfs_fs_ops_t *fs;
    block_dev_t *dev;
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

static vfs_mount_ctx_t g_oafs2_mount;
static vfs_mount_ctx_t g_fat32_mount;
static vfs_mount_ctx_t g_ext2_mount;

extern const vfs_fs_ops_t g_vfs_oafs2_ops;
extern const vfs_fs_ops_t g_vfs_fat32_ops;
extern const vfs_fs_ops_t g_vfs_ext2_ops;

static int backend_mount_one(const char *path, const vfs_fs_ops_t *fs,
                             int fs_id, vfs_mount_ctx_t *ctx,
                             block_dev_t *dev) {
    if (!path || !fs || !ctx || ctx->used) {
        return 0;
    }
    if (!dev) {
        return 0;
    }
    if (!fs->mount || fs->mount(dev) != 0) {
        return 0;
    }
    int root = fs->root ? fs->root() : -1;
    if (root < 0) {
        return 0;
    }
    ctx->fs = fs;
    ctx->dev = dev;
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

static int backend_apply_fstab(void) {
    vfs_node_t file;
    if (vfs_resolve_node("/ext2/etc/fstab", &file) < 0 ||
        file.type != OA_VFS_TYPE_FILE) {
        return 0;
    }
    char data[512];
    long n = vfs_node_read(&file, 0, data, sizeof(data) - 1);
    if (n <= 0) {
        return 0;
    }
    data[n] = 0;
    (void)vfs_write_file("/etc/fstab", data, (unsigned long)n);

    int changed = 0;
    char *p = data;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n') {
            p++;
        }
        if (*p) {
            *p++ = 0;
        }
        char *s = line;
        while (*s == ' ' || *s == '\t' || *s == '\r') {
            s++;
        }
        if (*s == 0 || *s == '#') {
            continue;
        }
        char *target = s;
        while (*s && *s != ' ' && *s != '\t' && *s != '\r') {
            s++;
        }
        if (*s == 0) {
            continue;
        }
        *s++ = 0;
        while (*s == ' ' || *s == '\t' || *s == '\r') {
            s++;
        }
        char *source = s;
        while (*s && *s != ' ' && *s != '\t' && *s != '\r') {
            s++;
        }
        *s = 0;
        if (target[0] != '/' || source[0] != '/') {
            continue;
        }
        vfs_node_t node;
        if (vfs_resolve_node(source, &node) < 0 ||
            node.type != OA_VFS_TYPE_DIR) {
            continue;
        }
        if (vfs_mount_node(target, &node) > 0) {
            changed = 1;
        }
    }
    return changed;
}

#ifdef OA_DEVICE_CONFIG_GENERATED
#include "oa_device_config.generated.h"
#endif

static const vfs_fs_ops_t *backend_ops_for(int fs_id) {
    if (fs_id == OA_VFS_FS_OAFS2) {
        return &g_vfs_oafs2_ops;
    }
    if (fs_id == OA_VFS_FS_FAT32) {
        return &g_vfs_fat32_ops;
    }
    if (fs_id == OA_VFS_FS_EXT2) {
        return &g_vfs_ext2_ops;
    }
    return 0;
}

static vfs_mount_ctx_t *backend_ctx_for(int fs_id) {
    if (fs_id == OA_VFS_FS_OAFS2) {
        return &g_oafs2_mount;
    }
    if (fs_id == OA_VFS_FS_FAT32) {
        return &g_fat32_mount;
    }
    if (fs_id == OA_VFS_FS_EXT2) {
        return &g_ext2_mount;
    }
    return 0;
}

int vfs_backend_mount_all(void) {
    int changed = 0;
#ifdef OA_DEVICE_CONFIG_GENERATED
    if (OA_CFG_BLOCK_MOUNT_COUNT > 0) {
        for (int i = 0; i < OA_CFG_BLOCK_MOUNT_COUNT; i++) {
            const oa_block_mount_cfg_t *mount = &g_oa_block_mounts[i];
            const vfs_fs_ops_t *ops = backend_ops_for(mount->fs_id);
            vfs_mount_ctx_t *ctx = backend_ctx_for(mount->fs_id);
            if (!ops || !ctx) {
                continue;
            }
            block_dev_t *dev = block_open(mount->device);
            if (!dev) {
                continue;
            }
            changed |= backend_mount_one(mount->path, ops, mount->fs_id,
                                         ctx, dev);
        }
        changed |= backend_apply_fstab();
        return changed ? 1 : 0;
    }
#endif
    /* Legacy profiles without `block.mounts`: probe all filesystems on the
     * first/default block device. */
    block_dev_t *dev = block_open(0);
    changed |= backend_mount_one("/mnt", &g_vfs_oafs2_ops,
                                 OA_VFS_FS_OAFS2, &g_oafs2_mount, dev);
    changed |= backend_mount_one("/fat", &g_vfs_fat32_ops, OA_VFS_FS_FAT32,
                                 &g_fat32_mount, dev);
    changed |= backend_mount_one("/ext2", &g_vfs_ext2_ops, OA_VFS_FS_EXT2,
                                 &g_ext2_mount, dev);
    changed |= backend_apply_fstab();
    return changed ? 1 : 0;
}
