/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for VFS DAC owner/other permission checks and caller uid context.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "vfs.h"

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

static long create_file(int pid, const char *path, const char *data) {
    int fd = vfs_open(pid, path,
                      OA_VFS_O_CREAT | OA_VFS_O_TRUNC | OA_VFS_O_WRONLY);
    if (fd < OA_VFS_FD_FIRST) {
        return fd;
    }
    long n = vfs_write(pid, fd, data, (unsigned long)strlen(data));
    (void)vfs_close(pid, fd);
    return n;
}

static void test_vfs_perm_bits(void) {
    oa_vfs_stat_t st;
    memset(&st, 0, sizeof(st));
    st.uid = 1000;
    st.mode = 0640;
    CHECK(vfs_perm(0, &st, OA_VFS_PERM_RWX) == 0);
    CHECK(vfs_perm(1000, &st, OA_VFS_PERM_READ | OA_VFS_PERM_WRITE) == 0);
    CHECK(vfs_perm(1000, &st, OA_VFS_PERM_EXEC) == -13);
    CHECK(vfs_perm(1001, &st, OA_VFS_PERM_READ) == -13);

    st.mode = 0644;
    CHECK(vfs_perm(1001, &st, OA_VFS_PERM_READ) == 0);
    CHECK(vfs_perm(1001, &st, OA_VFS_PERM_WRITE) == -13);
    CHECK(vfs_perm(1001, &st, OA_VFS_PERM_EXEC) == -13);
    CHECK(vfs_perm(1000, &st, 0) == 0);
    CHECK(vfs_perm(0, 0, OA_VFS_PERM_READ) == -22);

    st.uid = 1000;
    st.mode = 0777;
    CHECK(vfs_perm(1002, &st, OA_VFS_PERM_RWX) == 0);
}

static void test_user_isolation(void) {
    CHECK(vfs_init() == 0);
    CHECK(vfs_caller_uid() == 0);
    int pid = 201;

    /* Root prepares /users/<uid> private homes and a shared Public dir. */
    CHECK(vfs_mkdir(pid, "/users") == 0);
    CHECK(vfs_mkdir(pid, "/users/1000") == 0);
    CHECK(vfs_chown(pid, "/users/1000", 1000, 1000) == 0);
    CHECK(vfs_chmod(pid, "/users/1000", 0700) == 0);
    CHECK(vfs_mkdir(pid, "/users/1001") == 0);
    CHECK(vfs_chown(pid, "/users/1001", 1001, 1001) == 0);
    CHECK(vfs_chmod(pid, "/users/1001", 0700) == 0);
    CHECK(vfs_mkdir(pid, "/users/Public") == 0);
    CHECK(vfs_chmod(pid, "/users/Public", 0777) == 0);

    vfs_set_caller_uid(1001);
    CHECK(create_file(pid, "/users/1001/config.json", "secret") == 6);
    vfs_set_caller_uid(1000);
    CHECK(create_file(pid, "/users/1000/config.json", "mine") == 4);

    oa_vfs_stat_t st;
    CHECK(vfs_stat(pid, "/users/1000/config.json", &st) == 0);
    CHECK(st.uid == 1000);
    CHECK((st.mode & 0777U) == 0644U);
    CHECK(vfs_stat(pid, "/users/1001/config.json", &st) == -13);

    /* Own private file is readable and writable; other user's is denied. */
    int fd = vfs_open(pid, "/users/1000/config.json", OA_VFS_O_RDONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    char buf[16];
    long n = vfs_read(pid, fd, buf, sizeof(buf));
    CHECK(n == 4 && memcmp(buf, "mine", 4) == 0);
    CHECK(vfs_close(pid, fd) == 0);

    fd = vfs_open(pid, "/users/1000/config.json",
                  OA_VFS_O_WRONLY | OA_VFS_O_TRUNC);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "ok", 2) == 2);
    CHECK(vfs_close(pid, fd) == 0);

    CHECK(vfs_open(pid, "/users/1001/config.json", OA_VFS_O_RDONLY) ==
          -13);
    CHECK(vfs_open(pid, "/users/1001/config.json",
                   OA_VFS_O_WRONLY | OA_VFS_O_TRUNC) == -13);
    CHECK(vfs_mkdir(pid, "/users/1001/evil") == -13);
    CHECK(vfs_chdir(pid, "/users/1001") == -13);
    CHECK(vfs_chdir(pid, "/users/1000") == 0);

    /* Root-owned system directories deny non-root create/write/delete. */
    CHECK(vfs_open(pid, "/etc/version",
                   OA_VFS_O_WRONLY | OA_VFS_O_TRUNC) == -13);
    CHECK(vfs_open(pid, "/etc/evil.txt",
                   OA_VFS_O_CREAT | OA_VFS_O_WRONLY) == -13);
    CHECK(vfs_unlink(pid, "/etc/version") == -13);
    CHECK(vfs_open(pid, "/evil-root.txt",
                   OA_VFS_O_CREAT | OA_VFS_O_WRONLY) == -13);
    CHECK(vfs_open(pid, "/etc/version", OA_VFS_O_RDONLY) >=
          OA_VFS_FD_FIRST);
    fd = vfs_open(pid, "/etc/version", OA_VFS_O_RDONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_close(pid, fd) == 0);

    /* Own home and Public are writable; new inodes are owned by caller. */
    CHECK(vfs_mkdir(pid, "/users/1000/sub") == 0);
    CHECK(create_file(pid, "/users/1000/sub/note.txt", "note") == 4);
    CHECK(vfs_stat(pid, "/users/1000/sub/note.txt", &st) == 0);
    CHECK(st.uid == 1000);
    CHECK(create_file(pid, "/users/Public/a.txt", "pub") == 3);
    CHECK(vfs_stat(pid, "/users/Public/a.txt", &st) == 0);
    CHECK(st.uid == 1000);
    CHECK(create_file(pid, "/tmp/scratch.txt", "tmp") == 3);

    /* chmod allowed for owner/root only; chown is root-only. */
    CHECK(vfs_chmod(pid, "/users/1000/config.json", 0600) == 0);
    CHECK(vfs_chmod(pid, "/users/Public/a.txt", 0600) == 0);
    vfs_set_caller_uid(1001);
    CHECK(vfs_chmod(pid, "/users/Public/a.txt", 0644) == -1);
    vfs_set_caller_uid(1000);
    CHECK(vfs_chown(pid, "/users/1000/config.json", 1001, 1001) == -1);
    CHECK(vfs_lchown(pid, "/users/1000/config.json", 1001, 1001) == -1);

    /* Owner can remove own file in a shared dir; others cannot. */
    vfs_set_caller_uid(1001);
    CHECK(create_file(pid, "/users/Public/b.txt", "b") == 1);
    vfs_set_caller_uid(1000);
    CHECK(vfs_unlink(pid, "/users/Public/b.txt") == -13);
    CHECK(vfs_unlink(pid, "/users/Public/a.txt") == 0);

    /* Symlink cannot escape into another user's private home. */
    vfs_set_caller_uid(0);
    CHECK(vfs_symlink(pid, "/users/1001/config.json",
                      "/users/1000/link") == 0);
    vfs_set_caller_uid(1000);
    CHECK(vfs_open(pid, "/users/1000/link", OA_VFS_O_RDONLY) == -13);

    /* Root still bypasses DAC and can clean up. */
    vfs_set_caller_uid(0);
    CHECK(vfs_open(pid, "/users/1001/config.json", OA_VFS_O_RDONLY) >=
          OA_VFS_FD_FIRST);
    CHECK(vfs_unlink(pid, "/users/1000/link") == 0);
    CHECK(vfs_chown(pid, "/users/1000/config.json", 1000, 1000) == 0);
}

int main(void) {
    test_vfs_perm_bits();
    test_user_isolation();
    if (failures) {
        printf("vfs perm tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("vfs perm tests: all passed\n");
    return 0;
}
