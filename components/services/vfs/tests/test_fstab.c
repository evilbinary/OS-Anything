/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Host tests for the VFS fstab streaming parser and diagnostics.
 */

#include <stdio.h>
#include <string.h>

#include "block.h"
#include "runtime.h"
#include "vfs_internal.h"

static const char *g_fstab =
    "# comment before entries\r\n"
    "\r\n"
    "   # indented comment\r\n"
    "/bin /ext2/bin\r\n"
    "/bin /ext2/other\r\n"
    "relative /ext2/bin\r\n"
    "/badp rhs\r\n"
    "lonely\r\n"
    "dev0 /data unknownfs\r\n"
    "missing /bad fat32\r\n"
    "one two three four\r\n"
    "/bin /ext2/bin # trailing comment\r\n";

static const char *g_long_padding =
    "00000000000000000000000000000000000000000000000000";

static char g_fstab_data[1024];
static unsigned long g_fstab_len;
static char g_fstab_copy[2048];
static unsigned long g_fstab_copy_len;
static char g_mounted[16][64];
static int g_mounted_count;
static char g_log[4096];
static unsigned long g_log_len;

static const oa_log_ops_t g_test_log_ops;

static oa_status_t test_get_iface(oa_runtime_t *rt, oa_u32_t id,
                                  oa_u32_t index, oa_iface_t *out) {
    (void)rt;
    (void)index;
    if (!out || id != OA_IFACE_LOG) {
        return OA_ENOENT;
    }
    memset(out, 0, sizeof(*out));
    out->id = OA_IFACE_LOG;
    out->ops = &g_test_log_ops;
    out->ctx = 0;
    return OA_OK;
}

static const oa_runtime_ops_t g_test_rt_ops = {
    .size = sizeof(oa_runtime_ops_t),
    .abi_version = 1,
    .get_iface = test_get_iface,
    .count_iface = 0,
};

static oa_runtime_t g_test_rt = {
    .ops = &g_test_rt_ops,
    .ctx = 0,
    .ifaces = 0,
};

oa_runtime_t *runtime_default(void) {
    return &g_test_rt;
}

static void test_log_write(void *ctx, oa_u32_t level,
                           const oa_u8_t *data, oa_u64_t len) {
    (void)ctx;
    (void)level;
    if (!data) {
        return;
    }
    for (oa_u64_t i = 0; i < len && g_log_len + 1 < sizeof(g_log); i++) {
        g_log[g_log_len++] = (char)data[i];
    }
    g_log[g_log_len] = 0;
}

static const oa_log_ops_t g_test_log_ops = {
    .size = sizeof(oa_log_ops_t),
    .write = test_log_write,
};

static void test_append(const char *text) {
    while (*text && g_fstab_len + 1 < sizeof(g_fstab_data)) {
        g_fstab_data[g_fstab_len++] = *text++;
    }
    g_fstab_data[g_fstab_len] = 0;
}

long vfs_node_read(vfs_node_t *node, unsigned long offset, void *buf,
                   unsigned long len) {
    (void)node;
    if (!buf || offset >= g_fstab_len || len == 0) {
        return 0;
    }
    unsigned long avail = g_fstab_len - offset;
    if (len > avail) {
        len = avail;
    }
    memcpy(buf, g_fstab_data + offset, len);
    return (long)len;
}

int vfs_write_file(const char *path, const void *data, unsigned long len) {
    if (!path || strcmp(path, "/etc/fstab") != 0 || !data) {
        return -22;
    }
    if (len > sizeof(g_fstab_copy)) {
        len = sizeof(g_fstab_copy);
    }
    memcpy(g_fstab_copy, data, len);
    g_fstab_copy_len = len;
    return 0;
}

int vfs_resolve_node(const char *path, vfs_node_t *out) {
    if (!path || !out) {
        return -22;
    }
    if (strcmp(path, "/ext2/etc/fstab") == 0) {
        memset(out, 0, sizeof(*out));
        out->type = OA_VFS_TYPE_FILE;
        return 0;
    }
    if (strncmp(path, "/ext2/", 6) == 0 && path[6] != 0) {
        memset(out, 0, sizeof(*out));
        out->type = OA_VFS_TYPE_DIR;
        return 0;
    }
    return -2;
}

unsigned int vfs_caller_uid(void) {
    return 0;
}

int vfs_mount_node(const char *path, const vfs_node_t *root) {
    if (!path || !root) {
        return -22;
    }
    if (g_mounted_count >= (int)(sizeof(g_mounted) / sizeof(g_mounted[0]))) {
        return -28;
    }
    int n = 0;
    while (path[n] && n < 63) {
        g_mounted[g_mounted_count][n] = path[n];
        n++;
    }
    g_mounted[g_mounted_count][n] = 0;
    g_mounted_count++;
    return 1;
}

int block_open(const char *name) {
    if (!name || strcmp(name, "dev0") == 0) {
        return 0;
    }
    return -2;
}

static int fake_mount(int dev) {
    (void)dev;
    return 0;
}

static int fake_root(void) {
    return 1;
}

static int fake_stat(int node, oa_vfs_stat_t *out) {
    (void)node;
    if (!out) {
        return -22;
    }
    out->type = OA_VFS_TYPE_DIR;
    out->size = 0;
    return 0;
}

static long fake_readdir(int node, unsigned long index,
                         oa_vfs_dirent_t *out) {
    (void)node;
    (void)index;
    (void)out;
    return 0;
}

const vfs_fs_ops_t g_vfs_oafs2_ops = {
    .mount = fake_mount,
    .root = fake_root,
    .stat = fake_stat,
    .readdir = fake_readdir,
};

const vfs_fs_ops_t g_vfs_fat32_ops = {
    .mount = fake_mount,
    .root = fake_root,
    .stat = fake_stat,
    .readdir = fake_readdir,
};

const vfs_fs_ops_t g_vfs_ext2_ops = {
    .mount = fake_mount,
    .root = fake_root,
    .stat = fake_stat,
    .readdir = fake_readdir,
};

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static int log_has(const char *text) {
    return strstr(g_log, text) != NULL;
}

static int mounted_has(const char *path) {
    for (int i = 0; i < g_mounted_count; i++) {
        if (strcmp(g_mounted[i], path) == 0) {
            return 1;
        }
    }
    return 0;
}

int main(void) {
    test_append(g_fstab);
    for (int i = 0; i < 12; i++) {
        test_append("# ");
        test_append(g_long_padding);
        test_append("\n");
    }
    test_append("/long /ext2/long-tail");

    CHECK(vfs_backend_mount_all() == 1);
    CHECK(g_fstab_copy_len > 512);
    CHECK(mounted_has("/mnt"));
    CHECK(mounted_has("/fat"));
    CHECK(mounted_has("/ext2"));
    CHECK(mounted_has("/bin"));
    CHECK(mounted_has("/long"));
    CHECK(log_has("duplicate mountpoint"));
    CHECK(log_has("invalid mountpoint"));
    CHECK(log_has("expected 2 or 3 fields"));
    CHECK(log_has("unsupported filesystem"));
    CHECK(log_has("device not found"));
    CHECK(log_has("too many fields"));

    if (failures) {
        printf("vfs fstab tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("vfs fstab tests: ok\n");
    return 0;
}
