/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for VFS disk node metadata: stat/DAC propagation, chmod/chown
 * dispatch to the mounted filesystem, and owner assignment on creation.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "vfs_internal.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static const oa_mem_ops_t g_mem_ops;

static void *host_alloc(unsigned long size) {
    return malloc((size_t)size);
}

static oa_status_t test_mem_alloc(void *ctx, oa_u64_t size, oa_u64_t align,
                                  oa_u32_t flags, void **out) {
    (void)ctx;
    (void)align;
    (void)flags;
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    void *ptr = host_alloc((unsigned long)size);
    if (!ptr) {
        return OA_ENOMEM;
    }
    *out = ptr;
    return OA_OK;
}

static void test_mem_free(void *ctx, void *ptr) {
    (void)ctx;
    free(ptr);
}

static const oa_mem_ops_t g_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = test_mem_alloc,
    .free = test_mem_free,
};

static oa_status_t test_get_iface(oa_runtime_t *rt, oa_u32_t id,
                                  oa_u32_t index, oa_iface_t *out) {
    (void)rt;
    (void)index;
    if (!out || id != OA_IFACE_MEM) {
        return OA_ENOENT;
    }
    memset(out, 0, sizeof(*out));
    out->id = OA_IFACE_MEM;
    out->ops = &g_mem_ops;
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

int block_open(const char *name) {
    if (!name || strcmp(name, "root") == 0) {
        return 0;
    }
    return -2;
}

/* Minimal in-memory disk filesystem used to exercise the VFS disk adapter. */
#define FAKE_MAX 16
#define FAKE_DATA_MAX 64

typedef struct {
    int used;
    int type;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    unsigned long size;
    char path[64];
    char data[FAKE_DATA_MAX];
} fake_node_t;

static fake_node_t g_fake[FAKE_MAX];

static void fake_reset(void) {
    memset(g_fake, 0, sizeof(g_fake));
    g_fake[1].used = 1;
    g_fake[1].type = OA_VFS_TYPE_DIR;
    g_fake[1].mode = 0755U;
    strcpy(g_fake[1].path, "/");
    g_fake[2].used = 1;
    g_fake[2].type = OA_VFS_TYPE_DIR;
    g_fake[2].mode = 0700U;
    g_fake[2].uid = 1000;
    strcpy(g_fake[2].path, "/dir");
    g_fake[3].used = 1;
    g_fake[3].type = OA_VFS_TYPE_FILE;
    g_fake[3].mode = 0600U;
    g_fake[3].uid = 1000;
    g_fake[3].size = 6;
    strcpy(g_fake[3].path, "/secret");
    memcpy(g_fake[3].data, "secret", 6);
    g_fake[4].used = 1;
    g_fake[4].type = OA_VFS_TYPE_FILE;
    g_fake[4].mode = 0644U;
    g_fake[4].size = 3;
    strcpy(g_fake[4].path, "/pub");
    memcpy(g_fake[4].data, "pub", 3);
}

static int fake_by_path(const char *path) {
    for (int i = 1; i < FAKE_MAX; i++) {
        if (g_fake[i].used && strcmp(g_fake[i].path, path) == 0) {
            return i;
        }
    }
    return -2;
}

static int fake_mount(int dev) {
    (void)dev;
    fake_reset();
    return 0;
}

static int fake_fail_mount(int dev) {
    (void)dev;
    return -1;
}

static int fake_root(void) {
    return 1;
}

static int fake_lookup(const char *path) {
    return fake_by_path(path);
}

static int fake_lookup_parent(const char *path, int *parent, char *name,
                              unsigned long len) {
    if (!path || path[0] != '/' || !parent || !name || len == 0) {
        return -22;
    }
    const char *slash = 0;
    for (const char *p = path; *p; p++) {
        if (*p == '/') {
            slash = p;
        }
    }
    if (!slash || slash[1] == 0) {
        return -22;
    }
    char parent_path[64];
    unsigned long plen = (unsigned long)(slash - path);
    if (plen == 0) {
        strcpy(parent_path, "/");
    } else {
        if (plen >= sizeof(parent_path)) {
            return -36;
        }
        memcpy(parent_path, path, plen);
        parent_path[plen] = 0;
    }
    int id = fake_by_path(parent_path);
    if (id < 0) {
        return id;
    }
    unsigned long nlen = (unsigned long)strlen(slash + 1);
    if (nlen + 1 > len) {
        return -36;
    }
    memcpy(name, slash + 1, nlen + 1);
    *parent = id;
    return 0;
}

static int fake_alloc_node(int parent, const char *name, int type,
                           unsigned int mode) {
    char path[64];
    unsigned long plen = (unsigned long)strlen(g_fake[parent].path);
    if (plen == 1 && g_fake[parent].path[0] == '/') {
        snprintf(path, sizeof(path), "/%s", name);
    } else {
        snprintf(path, sizeof(path), "%s/%s", g_fake[parent].path, name);
    }
    if (fake_by_path(path) >= 0) {
        return -17;
    }
    for (int i = 1; i < FAKE_MAX; i++) {
        if (!g_fake[i].used) {
            memset(&g_fake[i], 0, sizeof(g_fake[i]));
            g_fake[i].used = 1;
            g_fake[i].type = type;
            g_fake[i].mode = mode;
            strcpy(g_fake[i].path, path);
            return i;
        }
    }
    return -28;
}

static int fake_create_file(int parent, const char *name) {
    if (parent < 0 || parent >= FAKE_MAX || !g_fake[parent].used) {
        return -22;
    }
    return fake_alloc_node(parent, name, OA_VFS_TYPE_FILE, 0644U);
}

static int fake_mkdir(int parent, const char *name) {
    if (parent < 0 || parent >= FAKE_MAX || !g_fake[parent].used) {
        return -22;
    }
    return fake_alloc_node(parent, name, OA_VFS_TYPE_DIR, 0755U);
}

static int fake_unlink(int parent, const char *name) {
    (void)parent;
    (void)name;
    return -95;
}

static int fake_rmdir(int parent, const char *name) {
    (void)parent;
    (void)name;
    return -95;
}

static long fake_read(int ino, unsigned long offset, void *buf,
                      unsigned long len) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used || !buf) {
        return -22;
    }
    if (offset >= g_fake[ino].size) {
        return 0;
    }
    unsigned long avail = g_fake[ino].size - offset;
    if (len > avail) {
        len = avail;
    }
    if (len > FAKE_DATA_MAX - offset) {
        len = FAKE_DATA_MAX - offset;
    }
    memcpy(buf, g_fake[ino].data + offset, len);
    return (long)len;
}

static long fake_write(int ino, unsigned long offset, const void *buf,
                       unsigned long len) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used || !buf) {
        return -22;
    }
    if (offset + len > FAKE_DATA_MAX) {
        return -28;
    }
    memcpy(g_fake[ino].data + offset, buf, len);
    if (offset + len > g_fake[ino].size) {
        g_fake[ino].size = offset + len;
    }
    return (long)len;
}

static int fake_truncate(int ino, unsigned long size) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used) {
        return -22;
    }
    if (size > FAKE_DATA_MAX) {
        return -28;
    }
    if (size > g_fake[ino].size) {
        memset(g_fake[ino].data + g_fake[ino].size, 0,
               size - g_fake[ino].size);
    }
    g_fake[ino].size = size;
    return 0;
}

static int fake_stat(int ino, oa_vfs_stat_t *out) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used || !out) {
        return -22;
    }
    out->type = g_fake[ino].type;
    out->size = g_fake[ino].size;
    out->mode = g_fake[ino].mode;
    out->uid = g_fake[ino].uid;
    out->gid = g_fake[ino].gid;
    return 0;
}

static int fake_chmod(int ino, unsigned int mode) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used) {
        return -22;
    }
    g_fake[ino].mode = mode & 07777U;
    return 0;
}

static int fake_chown(int ino, int uid, int gid) {
    if (ino < 1 || ino >= FAKE_MAX || !g_fake[ino].used) {
        return -22;
    }
    if (uid >= 0) {
        g_fake[ino].uid = (unsigned int)uid;
    }
    if (gid >= 0) {
        g_fake[ino].gid = (unsigned int)gid;
    }
    return 0;
}

static long fake_readdir(int ino, unsigned long index,
                         oa_vfs_dirent_t *out) {
    (void)ino;
    (void)index;
    (void)out;
    return 0;
}

const vfs_fs_ops_t g_vfs_oafs2_ops = {
    .mount = fake_fail_mount,
};

const vfs_fs_ops_t g_vfs_fat32_ops = {
    .mount = fake_fail_mount,
};

const vfs_fs_ops_t g_vfs_ext2_ops = {
    .mount = fake_mount,
    .root = fake_root,
    .lookup = fake_lookup,
    .lookup_parent = fake_lookup_parent,
    .read = fake_read,
    .write = fake_write,
    .truncate = fake_truncate,
    .create_file = fake_create_file,
    .mkdir = fake_mkdir,
    .unlink = fake_unlink,
    .rmdir = fake_rmdir,
    .readdir = fake_readdir,
    .stat = fake_stat,
    .chmod = fake_chmod,
    .chown = fake_chown,
};

static void test_disk_meta(void) {
    CHECK(vfs_init() == 0);
    int pid = 401;
    oa_vfs_stat_t st;

    CHECK(vfs_stat(pid, "/ext2/secret", &st) == 0);
    CHECK(st.uid == 1000 && (st.mode & 0777U) == 0600U);
    CHECK(vfs_stat(pid, "/ext2/pub", &st) == 0);
    CHECK(st.uid == 0 && (st.mode & 0777U) == 0644U);

    /* Root chmod/chown dispatches through disk node ops to the backend. */
    CHECK(vfs_chmod(pid, "/ext2/pub", 0640) == 0);
    CHECK(vfs_chown(pid, "/ext2/pub", 1001, 1001) == 0);
    CHECK(vfs_stat(pid, "/ext2/pub", &st) == 0);
    CHECK(st.uid == 1001 && st.gid == 1001 &&
          (st.mode & 0777U) == 0640U);

    /* Non-root DAC on disk nodes follows inode uid/mode. */
    vfs_set_caller_uid(1001);
    CHECK(vfs_open(pid, "/ext2/secret", OA_VFS_O_RDONLY) == -13);
    int fd = vfs_open(pid, "/ext2/pub", OA_VFS_O_RDONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    if (fd >= OA_VFS_FD_FIRST) {
        char buf[8];
        CHECK(vfs_read(pid, fd, buf, sizeof(buf)) == 3);
        CHECK(memcmp(buf, "pub", 3) == 0);
        CHECK(vfs_close(pid, fd) == 0);
    }
    int wfd = vfs_open(pid, "/ext2/pub", OA_VFS_O_WRONLY);
    CHECK(wfd >= OA_VFS_FD_FIRST);
    if (wfd >= OA_VFS_FD_FIRST) {
        CHECK(vfs_close(pid, wfd) == 0);
    }
    CHECK(vfs_chmod(pid, "/ext2/secret", 0666) == -1);
    CHECK(vfs_chown(pid, "/ext2/pub", 0, 0) == -1);

    /* New disk inodes are owned by the caller; directory DAC still applies. */
    vfs_set_caller_uid(1000);
    fd = vfs_open(pid, "/ext2/dir/new.txt",
                  OA_VFS_O_CREAT | OA_VFS_O_WRONLY | OA_VFS_O_TRUNC);
    CHECK(fd >= OA_VFS_FD_FIRST);
    if (fd >= OA_VFS_FD_FIRST) {
        CHECK(vfs_write(pid, fd, "new", 3) == 3);
        CHECK(vfs_close(pid, fd) == 0);
    }
    CHECK(vfs_stat(pid, "/ext2/dir/new.txt", &st) == 0);
    CHECK(st.uid == 1000 && st.gid == 0 && (st.mode & 0777U) == 0644U);
    CHECK(vfs_mkdir(pid, "/ext2/dir/sub") == 0);
    CHECK(vfs_stat(pid, "/ext2/dir/sub", &st) == 0);
    CHECK(st.uid == 1000 && st.gid == 0 && (st.mode & 0777U) == 0755U);
    CHECK(vfs_chmod(pid, "/ext2/dir/new.txt", 0600) == 0);

    vfs_set_caller_uid(1001);
    CHECK(vfs_open(pid, "/ext2/dir/other.txt",
                   OA_VFS_O_CREAT | OA_VFS_O_WRONLY) == -13);
    CHECK(vfs_mkdir(pid, "/ext2/dir/evil") == -13);
    CHECK(vfs_open(pid, "/ext2/dir/new.txt", OA_VFS_O_RDONLY) == -13);
    vfs_set_caller_uid(0);
}

int main(void) {
    test_disk_meta();
    if (failures) {
        printf("vfs disk meta tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("vfs disk meta tests: ok\n");
    return 0;
}
