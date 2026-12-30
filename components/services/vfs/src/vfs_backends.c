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
#include "runtime.h"
#include "string.h"

#if defined(__has_include)
#if __has_include("oa_app_config.generated.h")
#include "oa_app_config.generated.h"
#define OA_VFS_HAS_MOUNT_CONFIG 1
#endif
#endif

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
    if (ctx->fs->chown) {
        int orc = ctx->fs->chown(id, (int)vfs_caller_uid(), 0);
        if (orc < 0) {
            return orc;
        }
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

static int backend_rename(vfs_node_t *old_parent, const char *old_name,
                          vfs_node_t *new_parent, const char *new_name) {
    if (!old_parent || !new_parent || !old_name || !new_name ||
        !old_name[0] || !new_name[0]) {
        return -22;
    }
    if (old_parent->type != OA_VFS_TYPE_DIR ||
        new_parent->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (old_parent->ctx != new_parent->ctx) {
        return -18;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)old_parent->ctx;
    if (!ctx || !ctx->fs || !ctx->fs->rename) {
        return -95;
    }
    return ctx->fs->rename(old_parent->id, old_name, new_parent->id,
                           new_name);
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

static int backend_chmod(vfs_node_t *node, unsigned int mode) {
    if (!node) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs || !ctx->fs->chmod) {
        return -95;
    }
    return ctx->fs->chmod(node->id, mode);
}

static int backend_chown(vfs_node_t *node, int uid, int gid, int follow) {
    (void)follow;
    if (!node) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs || !ctx->fs->chown) {
        return -95;
    }
    return ctx->fs->chown(node->id, uid, gid);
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

static int backend_sync(vfs_node_t *node) {
    if (!node) {
        return -22;
    }
    vfs_mount_ctx_t *ctx = (vfs_mount_ctx_t *)node->ctx;
    if (!ctx || !ctx->fs || !ctx->fs->sync) {
        return 0;
    }
    return ctx->fs->sync(node->id);
}

static const vfs_node_ops_t g_disk_node_ops = {
    .lookup = backend_lookup,
    .create = backend_create,
    .unlink = backend_unlink,
    .rmdir = backend_rmdir,
    .rename = backend_rename,
    .read = backend_read,
    .write = backend_write,
    .truncate = backend_truncate,
    .stat = backend_stat,
    .readdir = backend_readdir,
    .sync = backend_sync,
    .chmod = backend_chmod,
    .chown = backend_chown,
};

static vfs_mount_ctx_t g_oafs2_mount;
static vfs_mount_ctx_t g_fat32_mount;
static vfs_mount_ctx_t g_ext2_mount;

extern const vfs_fs_ops_t g_vfs_oafs2_ops;
extern const vfs_fs_ops_t g_vfs_fat32_ops;
extern const vfs_fs_ops_t g_vfs_ext2_ops;

static void vfs_warn_msg(const char *text) {
    if (!text) {
        return;
    }
    oa_runtime_t *rt = runtime_default();
    if (!rt || !rt->ops || !rt->ops->get_iface) {
        return;
    }
    oa_iface_t iface;
    if (rt->ops->get_iface(rt, OA_IFACE_LOG, 0, &iface) != OA_OK) {
        return;
    }
    const oa_log_ops_t *ops = (const oa_log_ops_t *)iface.ops;
    if (ops && ops->write) {
        ops->write(iface.ctx, OA_LOG_WARN, (const oa_u8_t *)text,
                   (oa_u64_t)fs_text_len(text));
    }
}

static int backend_mount_one(const char *path, const vfs_fs_ops_t *fs,
                             int fs_id, vfs_mount_ctx_t *ctx,
                             int dev) {
    if (!path || !fs || !ctx) {
        return -22;
    }
    if (ctx->used) {
        return -16;
    }
    if (dev < 0 || !fs->mount) {
        return -19;
    }
    int mount_rc = fs->mount(dev);
    if (mount_rc != 0) {
        return mount_rc < 0 ? mount_rc : -5;
    }
    int root = fs->root ? fs->root() : -1;
    if (root < 0) {
        return -5;
    }
    ctx->fs = fs;
    ctx->fs_id = fs_id;
    ctx->root = root;
    ctx->used = 1;

    vfs_node_t node;
    int rc = backend_fill(&node, ctx, root, "/");
    if (rc < 0) {
        ctx->used = 0;
        return rc;
    }
    rc = vfs_mount_node(path, &node);
    if (rc < 0) {
        ctx->used = 0;
        return rc;
    }
    return rc > 0 ? 1 : 0;
}

static int backend_fs_ops(const char *name, const vfs_fs_ops_t **ops,
                          int *fs_id, vfs_mount_ctx_t **ctx);

#define FSTAB_MAX_LINE (OA_VFS_PATH_MAX * 3)
#define FSTAB_MAX_MOUNTS 16
#define FSTAB_CHUNK 64

typedef struct {
    vfs_node_t *node;
    unsigned long offset;
    char buf[FSTAB_CHUNK];
    unsigned long pos;
    unsigned long len;
    int eof;
} fstab_reader_t;

static char g_fstab_line[FSTAB_MAX_LINE];
static char g_fstab_copy[OA_VFS_FILE_MAX];
static char g_fstab_seen[FSTAB_MAX_MOUNTS][OA_VFS_PATH_MAX];
static int g_fstab_seen_count;

static unsigned long warn_append(char *buf, unsigned long pos,
                                 unsigned long cap, const char *text) {
    while (text && *text && pos + 1 < cap) {
        buf[pos++] = *text++;
    }
    buf[pos] = 0;
    return pos;
}

static unsigned long warn_append_u(char *buf, unsigned long pos,
                                   unsigned long cap, unsigned long value) {
    char digits[24];
    int n = 0;
    if (value == 0) {
        digits[n++] = '0';
    }
    while (value > 0 && n < (int)sizeof(digits)) {
        digits[n++] = (char)('0' + (int)(value % 10));
        value /= 10;
    }
    while (n > 0 && pos + 1 < cap) {
        buf[pos++] = digits[--n];
    }
    buf[pos] = 0;
    return pos;
}

static void fstab_warn(unsigned long line_no, const char *detail) {
    char buf[192];
    unsigned long pos = 0;
    pos = warn_append(buf, pos, sizeof(buf), "[vfs] fstab line ");
    pos = warn_append_u(buf, pos, sizeof(buf), line_no);
    pos = warn_append(buf, pos, sizeof(buf), ": ");
    pos = warn_append(buf, pos, sizeof(buf), detail);
    pos = warn_append(buf, pos, sizeof(buf), "\n");
    vfs_warn_msg(buf);
}

static int fstab_reader_fill(fstab_reader_t *r) {
    if (r->eof) {
        return 0;
    }
    long n = vfs_node_read(r->node, r->offset, r->buf, sizeof(r->buf));
    if (n <= 0) {
        r->eof = 1;
        r->pos = 0;
        r->len = 0;
        return 0;
    }
    r->offset += (unsigned long)n;
    r->pos = 0;
    r->len = (unsigned long)n;
    return 1;
}

static int fstab_reader_line(fstab_reader_t *r, char *line,
                             unsigned long cap, int *truncated) {
    unsigned long n = 0;
    int any = 0;
    *truncated = 0;
    for (;;) {
        if (r->pos >= r->len && !fstab_reader_fill(r)) {
            if (!any) {
                return 0;
            }
            line[n] = 0;
            return 1;
        }
        while (r->pos < r->len) {
            char c = r->buf[r->pos++];
            any = 1;
            if (c == '\n') {
                line[n] = 0;
                return 1;
            }
            if (c == '\r') {
                continue;
            }
            if (n + 1 < cap) {
                line[n++] = c;
            } else {
                *truncated = 1;
            }
        }
    }
}

static char *fstab_token(char **cursor) {
    char *s = *cursor;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (!*s || *s == '#') {
        *cursor = s;
        return 0;
    }
    char *start = s;
    while (*s && *s != ' ' && *s != '\t') {
        s++;
    }
    if (*s) {
        *s++ = 0;
    }
    *cursor = s;
    return start;
}

static int fstab_path_ok(const char *path) {
    unsigned long n = (unsigned long)fs_text_len(path);
    return path && path[0] == '/' && n > 1 && n < OA_VFS_PATH_MAX;
}

static int fstab_seen_has(const char *path) {
    for (int i = 0; i < g_fstab_seen_count; i++) {
        if (strcmp(g_fstab_seen[i], path) == 0) {
            return 1;
        }
    }
    return 0;
}

static int fstab_seen_add(const char *path) {
    if (g_fstab_seen_count >= FSTAB_MAX_MOUNTS) {
        return -28;
    }
    unsigned long n = (unsigned long)fs_text_len(path);
    if (n + 1 > OA_VFS_PATH_MAX) {
        return -36;
    }
    memcpy(g_fstab_seen[g_fstab_seen_count], path, n + 1);
    g_fstab_seen_count++;
    return 0;
}

static void fstab_copy_to_ramfs(vfs_node_t *file) {
    unsigned long used = 0;
    while (used < OA_VFS_FILE_MAX - 1) {
        long n = vfs_node_read(file, used, g_fstab_copy + used,
                               OA_VFS_FILE_MAX - 1 - used);
        if (n <= 0) {
            break;
        }
        used += (unsigned long)n;
    }
    if (used > 0) {
        (void)vfs_write_file("/etc/fstab", g_fstab_copy, used);
    }
}

static int backend_bind_default_mounts(const char *root_path) {
    static const char *const targets[] = {
        "/etc/desk", "/apps", "/usr/system", "/bin",
    };
    static const char *const sources[] = {
        "etc/desk", "apps", "usr/system", "bin",
    };
    if (!root_path || root_path[0] != '/') {
        return 0;
    }
    int changed = 0;
    for (unsigned long i = 0;
         i < sizeof(targets) / sizeof(targets[0]); i++) {
        if (fstab_seen_has(targets[i])) {
            continue;
        }
        char source_path[OA_VFS_PATH_MAX];
        unsigned long rlen = (unsigned long)fs_text_len(root_path);
        if (rlen > 1 && root_path[rlen - 1] == '/') {
            rlen--;
        }
        unsigned long slen = (unsigned long)fs_text_len(sources[i]);
        if (rlen + 1 + slen + 1 > sizeof(source_path)) {
            continue;
        }
        unsigned long pos = 0;
        for (unsigned long k = 0; k < rlen; k++) {
            source_path[pos++] = root_path[k];
        }
        source_path[pos++] = '/';
        for (unsigned long k = 0; k < slen; k++) {
            source_path[pos++] = sources[i][k];
        }
        source_path[pos] = 0;
        vfs_node_t node;
        if (vfs_resolve_node(source_path, &node) < 0 ||
            node.type != OA_VFS_TYPE_DIR) {
            continue;
        }
        if (fstab_seen_add(targets[i]) != 0) {
            continue;
        }
        if (vfs_mount_node(targets[i], &node) >= 0) {
            changed = 1;
        }
    }
    return changed;
}

static int backend_apply_fstab(const char *root_path) {
    if (!root_path || root_path[0] != '/') {
        root_path = "/ext2";
    }
    char source_path[OA_VFS_PATH_MAX];
    unsigned long root_len = (unsigned long)fs_text_len(root_path);
    const char suffix[] = "/etc/fstab";
    if (root_len + sizeof(suffix) > sizeof(source_path)) {
        return 0;
    }
    unsigned long pos = 0;
    while (pos < root_len) {
        source_path[pos] = root_path[pos];
        pos++;
    }
    if (pos > 1 && source_path[pos - 1] == '/') {
        pos--;
    }
    for (unsigned long i = 0; i < sizeof(suffix); i++) {
        source_path[pos++] = suffix[i];
    }

    vfs_node_t file;
    if (vfs_resolve_node(source_path, &file) < 0 ||
        file.type != OA_VFS_TYPE_FILE) {
        return 0;
    }
    fstab_copy_to_ramfs(&file);

    fstab_reader_t reader;
    memset(&reader, 0, sizeof(reader));
    reader.node = &file;

    g_fstab_seen_count = 0;
    if (fstab_path_ok(root_path)) {
        (void)fstab_seen_add(root_path);
    }
    int changed = 0;
    unsigned long line_no = 0;
    int truncated = 0;
    while (fstab_reader_line(&reader, g_fstab_line, sizeof(g_fstab_line),
                             &truncated)) {
        line_no++;
        if (truncated) {
            fstab_warn(line_no, "line too long");
            continue;
        }
        char *cursor = g_fstab_line;
        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        if (!*cursor || *cursor == '#') {
            continue;
        }
        char *first = fstab_token(&cursor);
        char *second = fstab_token(&cursor);
        if (!first || !second) {
            fstab_warn(line_no, "expected 2 or 3 fields");
            continue;
        }
        char *third = fstab_token(&cursor);
        char *extra = fstab_token(&cursor);
        if (extra) {
            fstab_warn(line_no, "too many fields");
            continue;
        }
        if (third) {
            /* device mountpoint fs */
            if (!fstab_path_ok(second)) {
                fstab_warn(line_no, "invalid mountpoint");
                continue;
            }
            if (fstab_seen_has(second)) {
                fstab_warn(line_no, "duplicate mountpoint");
                continue;
            }
            if (fstab_seen_add(second) != 0) {
                fstab_warn(line_no, "too many mountpoints");
                continue;
            }
            const vfs_fs_ops_t *ops = 0;
            int fs_id = 0;
            vfs_mount_ctx_t *ctx = 0;
            if (backend_fs_ops(third, &ops, &fs_id, &ctx) != 0) {
                fstab_warn(line_no, "unsupported filesystem");
                continue;
            }
            int dev = block_open(first);
            if (dev < 0) {
                fstab_warn(line_no, "device not found");
                continue;
            }
            int rc = backend_mount_one(second, ops, fs_id, ctx, dev);
            if (rc < 0) {
                fstab_warn(line_no, "device mount failed");
                continue;
            }
            if (rc > 0) {
                changed = 1;
            }
            continue;
        }
        /* target source directory bind mount */
        if (!fstab_path_ok(first)) {
            fstab_warn(line_no, "invalid mountpoint");
            continue;
        }
        if (!fstab_path_ok(second)) {
            fstab_warn(line_no, "invalid source path");
            continue;
        }
        if (fstab_seen_has(first)) {
            fstab_warn(line_no, "duplicate mountpoint");
            continue;
        }
        if (fstab_seen_add(first) != 0) {
            fstab_warn(line_no, "too many mountpoints");
            continue;
        }
        vfs_node_t node;
        if (vfs_resolve_node(second, &node) < 0 ||
            node.type != OA_VFS_TYPE_DIR) {
            fstab_warn(line_no, "bind source not found");
            continue;
        }
        int rc = vfs_mount_node(first, &node);
        if (rc < 0) {
            fstab_warn(line_no, "bind mount failed");
            continue;
        }
        if (rc > 0) {
            changed = 1;
        }
    }
    return changed;
}

static int backend_fs_ops(const char *name, const vfs_fs_ops_t **ops,
                          int *fs_id, vfs_mount_ctx_t **ctx) {
    if (!name || !ops || !fs_id || !ctx) {
        return -22;
    }
    if (strcmp(name, "oafs2") == 0 || strcmp(name, "oafs") == 0) {
        *ops = &g_vfs_oafs2_ops;
        *fs_id = OA_VFS_FS_OAFS2;
        *ctx = &g_oafs2_mount;
        return 0;
    }
    if (strcmp(name, "fat32") == 0) {
        *ops = &g_vfs_fat32_ops;
        *fs_id = OA_VFS_FS_FAT32;
        *ctx = &g_fat32_mount;
        return 0;
    }
    if (strcmp(name, "ext2") == 0) {
        *ops = &g_vfs_ext2_ops;
        *fs_id = OA_VFS_FS_EXT2;
        *ctx = &g_ext2_mount;
        return 0;
    }
    return -22;
}

static int g_mount_ready;

int vfs_backend_mount_ready(void) {
    return g_mount_ready ? 1 : 0;
}

int vfs_backend_mount_all(void) {
    if (g_mount_ready) {
        return 0;
    }
    int changed = 0;
#ifdef OA_VFS_HAS_MOUNT_CONFIG
    if (OA_APP_ROOT_FS[0] != 0 && OA_APP_ROOT_PATH[0] != 0) {
        const vfs_fs_ops_t *ops = 0;
        int fs_id = 0;
        vfs_mount_ctx_t *ctx = 0;
        if (backend_fs_ops(OA_APP_ROOT_FS, &ops, &fs_id, &ctx) != 0) {
            vfs_warn_msg("[vfs] root: unsupported filesystem\n");
            return 0;
        }
        int dev = OA_APP_ROOT_DEVICE[0] != 0
                      ? block_open(OA_APP_ROOT_DEVICE)
                      : block_open(0);
        if (dev < 0) {
            vfs_warn_msg("[vfs] root: device not found\n");
            return 0;
        }
        int rc = backend_mount_one(OA_APP_ROOT_PATH, ops, fs_id, ctx, dev);
        if (rc < 0 && rc != -16) {
            (void)block_close(dev);
            vfs_warn_msg("[vfs] root: mount failed\n");
            return 0;
        }
        if (rc > 0) {
            changed = 1;
        }
        if (backend_apply_fstab(OA_APP_ROOT_PATH) > 0) {
            changed = 1;
        }
        if (backend_bind_default_mounts(OA_APP_ROOT_PATH) > 0) {
            changed = 1;
        }
        g_mount_ready = 1;
        return changed ? 1 : 0;
    }
#endif
    int dev = block_open(0);
    int rc = backend_mount_one("/mnt", &g_vfs_oafs2_ops,
                               OA_VFS_FS_OAFS2, &g_oafs2_mount, dev);
    if (rc > 0) {
        changed = 1;
    }
    rc = backend_mount_one("/fat", &g_vfs_fat32_ops, OA_VFS_FS_FAT32,
                           &g_fat32_mount, dev);
    if (rc > 0) {
        changed = 1;
    }
    rc = backend_mount_one("/ext2", &g_vfs_ext2_ops, OA_VFS_FS_EXT2,
                           &g_ext2_mount, dev);
    if (rc > 0) {
        changed = 1;
    }
    if (backend_apply_fstab("/ext2") > 0) {
        changed = 1;
    }
    g_mount_ready = 1;
    return changed ? 1 : 0;
}
