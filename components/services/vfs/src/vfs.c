/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "vfs.h"

#define OA_VFS_MAX_FDS 8

typedef struct {
    const char *path;
    const char *data;
    unsigned long size;
} oa_ram_file_t;

typedef struct {
    int used;
    int file;
    unsigned long offset;
} oa_vfs_fd_t;

static const oa_ram_file_t g_files[] = {
    {"/hello.txt", "hello from ramfs\n", 17},
    {"/motd", "OS-Anything ramfs\n", 18},
};

static oa_vfs_fd_t g_fds[OA_VFS_MAX_FDS];

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);

int vfs_init(void) {
    for (int i = 0; i < OA_VFS_MAX_FDS; i++) {
        g_fds[i].used = 0;
        g_fds[i].file = -1;
        g_fds[i].offset = 0;
    }
    return 0;
}

int vfs_open(const char *path, int flags) {
    (void)flags;
    if (!path) {
        return -22;
    }
    int file = -1;
    for (int i = 0; i < (int)(sizeof(g_files) / sizeof(g_files[0])); i++) {
        if (strcmp(path, g_files[i].path) == 0) {
            file = i;
            break;
        }
    }
    if (file < 0) {
        return -2;
    }
    for (int fd = 0; fd < OA_VFS_MAX_FDS; fd++) {
        if (!g_fds[fd].used) {
            g_fds[fd].used = 1;
            g_fds[fd].file = file;
            g_fds[fd].offset = 0;
            return fd;
        }
    }
    return -24;
}

long vfs_read(int fd, void *buf, unsigned long len) {
    if (fd < 0 || fd >= OA_VFS_MAX_FDS || !g_fds[fd].used || !buf) {
        return -22;
    }
    const oa_ram_file_t *file = &g_files[g_fds[fd].file];
    unsigned long remaining = file->size - g_fds[fd].offset;
    if (len > remaining) {
        len = remaining;
    }
    memcpy(buf, file->data + g_fds[fd].offset, len);
    g_fds[fd].offset += len;
    return (long)len;
}

long vfs_write(int fd, const void *buf, unsigned long len) {
    (void)fd;
    (void)buf;
    (void)len;
    return -38;
}

int vfs_close(int fd) {
    if (fd < 0 || fd >= OA_VFS_MAX_FDS || !g_fds[fd].used) {
        return -22;
    }
    g_fds[fd].used = 0;
    return 0;
}
