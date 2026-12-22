/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Host tests for the VFS write-combining buffer:
 * sequential writes, 4 KiB crossing, seek overwrite, read/stat flush,
 * dup/dup2, shared open file descriptions, and close/process-exit flush.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "vfs_internal.h"

#define MOCK_FILES 8
#define MOCK_FILE_SIZE 16384
#define MOCK_WRITE_LOG 32

typedef struct {
    int used;
    char name[OA_VFS_NAME_MAX + 1];
    unsigned long size;
    unsigned char data[MOCK_FILE_SIZE];
} mock_file_t;

typedef struct {
    unsigned long offset;
    unsigned long len;
} mock_write_t;

static mock_file_t g_files[MOCK_FILES];
static mock_write_t g_writes[MOCK_WRITE_LOG];
static int g_write_count;
static int g_read_count;

static const oa_mem_ops_t g_mem_ops;

static oa_status_t test_mem_alloc(void *ctx, oa_u64_t size, oa_u64_t align,
                                  oa_u32_t flags, void **out) {
    (void)ctx;
    (void)align;
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    void *ptr = malloc((size_t)size);
    if (!ptr) {
        return OA_ENOMEM;
    }
    if (flags & OA_ALLOC_ZERO) {
        memset(ptr, 0, (size_t)size);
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

static int mock_index_for_name(const char *name) {
    if (!name) {
        return -1;
    }
    for (int i = 0; i < MOCK_FILES; i++) {
        if (g_files[i].used && strcmp(g_files[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int mock_index_for_node(const vfs_node_t *node) {
    if (!node || node->type != OA_VFS_TYPE_FILE) {
        return -1;
    }
    int index = node->id - 1;
    if (index < 0 || index >= MOCK_FILES || !g_files[index].used) {
        return -1;
    }
    return index;
}

static const vfs_node_ops_t g_mock_ops;

static void mock_node(int index, vfs_node_t *out) {
    memset(out, 0, sizeof(*out));
    out->fs = OA_VFS_FS_EXT2;
    out->id = index + 1;
    out->type = OA_VFS_TYPE_FILE;
    out->ops = &g_mock_ops;
}

static int mock_lookup(vfs_node_t *dir, const char *name, vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR || dir->id != 0) {
        return -20;
    }
    int index = mock_index_for_name(name);
    if (index < 0) {
        return -2;
    }
    mock_node(index, out);
    return 0;
}

static int mock_create(vfs_node_t *dir, const char *name, int type,
                       vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out || type != OA_VFS_TYPE_FILE) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR || dir->id != 0) {
        return -20;
    }
    if (mock_index_for_name(name) >= 0) {
        return -17;
    }
    int index = -1;
    for (int i = 0; i < MOCK_FILES; i++) {
        if (!g_files[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        return -28;
    }
    memset(&g_files[index], 0, sizeof(g_files[index]));
    g_files[index].used = 1;
    strncpy(g_files[index].name, name, OA_VFS_NAME_MAX);
    g_files[index].name[OA_VFS_NAME_MAX] = 0;
    mock_node(index, out);
    return 0;
}

static long mock_read(vfs_node_t *node, unsigned long offset, void *buf,
                      unsigned long len) {
    int index = mock_index_for_node(node);
    if (index < 0) {
        return -2;
    }
    if (!buf && len) {
        return -22;
    }
    g_read_count++;
    mock_file_t *file = &g_files[index];
    if (offset >= file->size || len == 0) {
        return 0;
    }
    unsigned long avail = file->size - offset;
    if (len > avail) {
        len = avail;
    }
    memcpy(buf, file->data + offset, len);
    return (long)len;
}

static long mock_write(vfs_node_t *node, unsigned long offset, const void *buf,
                       unsigned long len) {
    int index = mock_index_for_node(node);
    if (index < 0) {
        return -2;
    }
    if (!buf && len) {
        return -22;
    }
    if (offset > MOCK_FILE_SIZE || len > MOCK_FILE_SIZE - offset) {
        return -28;
    }
    if (g_write_count < MOCK_WRITE_LOG) {
        g_writes[g_write_count].offset = offset;
        g_writes[g_write_count].len = len;
    }
    g_write_count++;
    mock_file_t *file = &g_files[index];
    memcpy(file->data + offset, buf, len);
    if (offset + len > file->size) {
        file->size = offset + len;
    }
    return (long)len;
}

static int mock_truncate(vfs_node_t *node, unsigned long size) {
    int index = mock_index_for_node(node);
    if (index < 0) {
        return -2;
    }
    if (size > MOCK_FILE_SIZE) {
        return -22;
    }
    mock_file_t *file = &g_files[index];
    if (size < file->size) {
        memset(file->data + size, 0, file->size - size);
    }
    file->size = size;
    return 0;
}

static int mock_stat(vfs_node_t *node, oa_vfs_stat_t *out) {
    int index = mock_index_for_node(node);
    if (index < 0 || !out) {
        return -2;
    }
    out->type = OA_VFS_TYPE_FILE;
    out->size = g_files[index].size;
    return 0;
}

static long mock_readdir(vfs_node_t *node, unsigned long index,
                         oa_vfs_dirent_t *out) {
    (void)node;
    (void)index;
    (void)out;
    return 0;
}

static const vfs_node_ops_t g_mock_ops = {
    .lookup = mock_lookup,
    .create = mock_create,
    .read = mock_read,
    .write = mock_write,
    .truncate = mock_truncate,
    .stat = mock_stat,
    .readdir = mock_readdir,
};

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void reset_backend(void) {
    memset(g_files, 0, sizeof(g_files));
    memset(g_writes, 0, sizeof(g_writes));
    g_write_count = 0;
    g_read_count = 0;
}

static mock_file_t *file_named(const char *name) {
    int index = mock_index_for_name(name);
    if (index < 0) {
        return NULL;
    }
    return &g_files[index];
}

static int open_test_file(int pid, const char *name, int flags) {
    char path[64];
    snprintf(path, sizeof(path), "/test/%s", name);
    return vfs_open(pid, path, flags);
}

static void test_sequential_and_close_flush(void) {
    reset_backend();
    int pid = 101;
    int fd = open_test_file(pid, "seq",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "abc", 3) == 3);
    CHECK(vfs_write(pid, fd, "defgh", 5) == 5);
    CHECK(g_write_count == 0);
    CHECK(vfs_close(pid, fd) == 0);
    CHECK(g_write_count == 1);
    CHECK(g_writes[0].offset == 0);
    CHECK(g_writes[0].len == 8);
    mock_file_t *file = file_named("seq");
    CHECK(file != NULL && file->size == 8);
    CHECK(memcmp(file->data, "abcdefgh", 8) == 0);
}

static void test_cross_4k_and_close_flush(void) {
    reset_backend();
    int pid = 102;
    int fd = open_test_file(pid, "cross",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    static unsigned char data[5000];
    for (unsigned long i = 0; i < sizeof(data); i++) {
        data[i] = (unsigned char)(i * 37U + 11U);
    }
    unsigned long offset = 0;
    while (offset < sizeof(data)) {
        unsigned long chunk = sizeof(data) - offset;
        if (chunk > 37) {
            chunk = 37;
        }
        CHECK(vfs_write(pid, fd, data + offset, chunk) == (long)chunk);
        offset += chunk;
    }
    CHECK(g_write_count == 1);
    CHECK(g_writes[0].offset == 0);
    CHECK(g_writes[0].len == 4096);
    CHECK(vfs_close(pid, fd) == 0);
    CHECK(g_write_count == 2);
    CHECK(g_writes[1].offset == 4096);
    CHECK(g_writes[1].len == 904);
    mock_file_t *file = file_named("cross");
    CHECK(file != NULL && file->size == sizeof(data));
    CHECK(file != NULL && memcmp(file->data, data, sizeof(data)) == 0);
}

static void test_seek_overwrite(void) {
    reset_backend();
    int pid = 103;
    int fd = open_test_file(pid, "seek",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    char a[100];
    memset(a, 'A', sizeof(a));
    CHECK(vfs_write(pid, fd, a, sizeof(a)) == (long)sizeof(a));
    CHECK(g_write_count == 0);
    CHECK(vfs_seek(pid, fd, 20, OA_VFS_SEEK_SET) == 20);
    CHECK(g_write_count == 1);
    CHECK(g_writes[0].offset == 0);
    CHECK(g_writes[0].len == 100);
    char b[10];
    memset(b, 'B', sizeof(b));
    CHECK(vfs_write(pid, fd, b, sizeof(b)) == (long)sizeof(b));
    CHECK(g_write_count == 1);
    CHECK(vfs_close(pid, fd) == 0);
    CHECK(g_write_count == 2);
    CHECK(g_writes[1].offset == 20);
    CHECK(g_writes[1].len == 10);
    mock_file_t *file = file_named("seek");
    CHECK(file != NULL && file->size == 100);
    CHECK(file != NULL && memcmp(file->data, a, 20) == 0);
    CHECK(file != NULL && memcmp(file->data + 20, b, 10) == 0);
    CHECK(file != NULL && memcmp(file->data + 30, a, 70) == 0);
}

static void test_flush_before_read_and_stat(void) {
    int pid = 104;
    oa_vfs_stat_t st;

    /* stat(path) must flush buffered writes so size reflects them. */
    reset_backend();
    int fd = open_test_file(pid, "stat",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "hello", 5) == 5);
    CHECK(g_write_count == 0);
    CHECK(vfs_stat(pid, "/test/stat", &st) == 0);
    CHECK(g_write_count == 1);
    CHECK(st.type == OA_VFS_TYPE_FILE && st.size == 5);
    CHECK(vfs_close(pid, fd) == 0);

    /* fstat(fd) also flushes. */
    reset_backend();
    fd = open_test_file(pid, "fstat",
                        OA_VFS_O_CREAT | OA_VFS_O_TRUNC | OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "abcde", 5) == 5);
    CHECK(g_write_count == 0);
    CHECK(vfs_fstat(pid, fd, &st) == 0);
    CHECK(g_write_count == 1);
    CHECK(st.size == 5);
    CHECK(vfs_close(pid, fd) == 0);

    /* read() must flush the same descriptor before reading. */
    reset_backend();
    fd = open_test_file(pid, "read",
                        OA_VFS_O_CREAT | OA_VFS_O_TRUNC | OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "xyz", 3) == 3);
    CHECK(g_write_count == 0);
    char buf[8];
    CHECK(vfs_read(pid, fd, buf, sizeof(buf)) == 0);
    CHECK(g_write_count == 1);
    CHECK(g_read_count == 1);
    CHECK(vfs_seek(pid, fd, 0, OA_VFS_SEEK_SET) == 0);
    CHECK(vfs_read(pid, fd, buf, sizeof(buf)) == 3);
    CHECK(memcmp(buf, "xyz", 3) == 0);
    CHECK(vfs_close(pid, fd) == 0);
}

static void test_dup_and_dup2_flush(void) {
    int pid = 105;
    reset_backend();
    int fd = open_test_file(pid, "dup",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "dup", 3) == 3);
    CHECK(g_write_count == 0);
    int dupfd = vfs_dup(pid, pid, fd);
    CHECK(dupfd >= OA_VFS_FD_FIRST && dupfd != fd);
    CHECK(g_write_count == 1);
    CHECK(g_writes[0].offset == 0 && g_writes[0].len == 3);
    CHECK(vfs_write(pid, dupfd, "more", 4) == 4);
    CHECK(g_write_count == 1);
    CHECK(vfs_close(pid, dupfd) == 0);
    CHECK(g_write_count == 2);
    CHECK(g_writes[1].offset == 3 && g_writes[1].len == 4);
    CHECK(vfs_close(pid, fd) == 0);
    CHECK(g_write_count == 2);
    mock_file_t *file = file_named("dup");
    CHECK(file != NULL && file->size == 7);
    CHECK(file != NULL && memcmp(file->data, "dupmore", 7) == 0);

    /* dup2 over a live descriptor flushes both source and replaced target. */
    int pid2 = 106;
    reset_backend();
    int src = open_test_file(pid2, "src",
                             OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                 OA_VFS_O_WRONLY);
    int dst = open_test_file(pid2, "dst",
                             OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                 OA_VFS_O_WRONLY);
    CHECK(src >= OA_VFS_FD_FIRST && dst >= OA_VFS_FD_FIRST &&
          src != dst);
    CHECK(vfs_write(pid2, src, "src", 3) == 3);
    CHECK(vfs_write(pid2, dst, "old", 3) == 3);
    CHECK(g_write_count == 0);
    CHECK(vfs_dup2(pid2, src, dst) == dst);
    CHECK(g_write_count == 2);
    CHECK(vfs_write(pid2, dst, "new", 3) == 3);
    CHECK(g_write_count == 2);
    CHECK(vfs_close(pid2, dst) == 0);
    CHECK(g_write_count == 3);
    CHECK(vfs_close(pid2, src) == 0);
    file = file_named("src");
    CHECK(file != NULL && file->size == 6);
    CHECK(file != NULL && memcmp(file->data, "srcnew", 6) == 0);
    file = file_named("dst");
    CHECK(file != NULL && file->size == 3);
    CHECK(file != NULL && memcmp(file->data, "old", 3) == 0);
}

static void test_dup_shares_offset(void) {
    int pid = 108;
    reset_backend();
    int fd = open_test_file(pid, "shareddup",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "abcdef", 6) == 6);
    CHECK(vfs_close(pid, fd) == 0);
    fd = open_test_file(pid, "shareddup", OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    int dupfd = vfs_dup(pid, pid, fd);
    CHECK(dupfd >= OA_VFS_FD_FIRST && dupfd != fd);
    char c = 0;
    CHECK(vfs_read(pid, fd, &c, 1) == 1 && c == 'a');
    CHECK(vfs_read(pid, dupfd, &c, 1) == 1 && c == 'b');
    CHECK(vfs_seek(pid, dupfd, 4, OA_VFS_SEEK_SET) == 4);
    CHECK(vfs_read(pid, fd, &c, 1) == 1 && c == 'e');
    CHECK(vfs_close(pid, dupfd) == 0);
    CHECK(vfs_close(pid, fd) == 0);
}

static void test_clone_shares_ofd(void) {
    int parent = 109;
    int child = 110;
    reset_backend();
    int fd = open_test_file(parent, "sharedfork",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(parent, fd, "abcdef", 6) == 6);
    CHECK(vfs_close(parent, fd) == 0);
    fd = open_test_file(parent, "sharedfork", OA_VFS_O_RDWR);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_clone_process(parent, child) == 0);
    char c = 0;
    CHECK(vfs_read(parent, fd, &c, 1) == 1 && c == 'a');
    CHECK(vfs_read(child, fd, &c, 1) == 1 && c == 'b');
    CHECK(vfs_seek(child, fd, 4, OA_VFS_SEEK_SET) == 4);
    CHECK(vfs_read(parent, fd, &c, 1) == 1 && c == 'e');
    CHECK(vfs_close(parent, fd) == 0);
    CHECK(vfs_read(child, fd, &c, 1) == 1 && c == 'f');
    CHECK(vfs_close(child, fd) == 0);

    /* Buffered writes share the same OFD across fork. */
    reset_backend();
    int p2 = 111;
    int c2 = 112;
    int wfd = open_test_file(p2, "sharedwrite",
                             OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                 OA_VFS_O_RDWR);
    CHECK(wfd >= OA_VFS_FD_FIRST);
    CHECK(vfs_clone_process(p2, c2) == 0);
    CHECK(vfs_write(p2, wfd, "ab", 2) == 2);
    CHECK(vfs_write(c2, wfd, "cd", 2) == 2);
    CHECK(g_write_count == 0);
    CHECK(vfs_close(c2, wfd) == 0);
    CHECK(g_write_count == 1);
    mock_file_t *file = file_named("sharedwrite");
    CHECK(file != NULL && file->size == 4);
    CHECK(file != NULL && memcmp(file->data, "abcd", 4) == 0);
    CHECK(vfs_close(p2, wfd) == 0);
    CHECK(g_write_count == 1);
}

static void test_process_cleanup_flush(void) {
    reset_backend();
    int pid = 107;
    int fd = open_test_file(pid, "exit",
                            OA_VFS_O_CREAT | OA_VFS_O_TRUNC |
                                OA_VFS_O_WRONLY);
    CHECK(fd >= OA_VFS_FD_FIRST);
    CHECK(vfs_write(pid, fd, "gone", 4) == 4);
    CHECK(g_write_count == 0);
    CHECK(vfs_process_cleanup(pid) == 0);
    CHECK(g_write_count == 1);
    CHECK(g_writes[0].offset == 0 && g_writes[0].len == 4);
    CHECK(!vfs_fd_valid(pid, fd));
    CHECK(vfs_write(pid, fd, "x", 1) < 0);
    mock_file_t *file = file_named("exit");
    CHECK(file != NULL && file->size == 4);
    CHECK(file != NULL && memcmp(file->data, "gone", 4) == 0);
}

int vfs_backend_store_init(void) {
    return -1;
}

long vfs_backend_store_load(void *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return -1;
}

int vfs_backend_store_save(const void *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return -1;
}

int vfs_backend_mount_all(void) {
    return 0;
}

int main(void) {
    CHECK(vfs_init() == 0);

    vfs_node_t root;
    memset(&root, 0, sizeof(root));
    root.ops = &g_mock_ops;
    root.fs = OA_VFS_FS_EXT2;
    root.id = 0;
    root.type = OA_VFS_TYPE_DIR;
    CHECK(vfs_mount_node("/test", &root) >= 0);

    test_sequential_and_close_flush();
    test_cross_4k_and_close_flush();
    test_seek_overwrite();
    test_flush_before_read_and_stat();
    test_dup_and_dup2_flush();
    test_dup_shares_offset();
    test_clone_shares_ofd();
    test_process_cleanup_flush();

    if (failures) {
        printf("vfs write buffer tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("vfs write buffer tests: ok\n");
    return 0;
}
