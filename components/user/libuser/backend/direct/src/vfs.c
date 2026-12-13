/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Minimal read-only direct vfs for unikernel demos.  It provides the weak
 * vfs_* symbols used by backend/direct/src/direct.c, so oa_open/read/... work
 * in the kernel image without a separate VFS service.
 */

#define VFS_DIRECT_MAX_FDS 16
#define VFS_DIRECT_FD_FIRST 3

typedef struct {
    int type;
    unsigned long size;
} vfs_stat_compat_t;

typedef struct {
    int used;
    int file;
    unsigned long off;
} vfs_fd_t;

static const char *const g_names[] = {"/hello.txt"};
static const char *const g_contents[] = {"hello from unikernel vfs\n"};
static const unsigned long g_sizes[] = {25};
#define VFS_FILES 1

static vfs_fd_t g_fds[VFS_DIRECT_MAX_FDS];

static int path_file(const char *path) {
    if (!path) {
        return -1;
    }
    for (int i = 0; i < VFS_FILES; i++) {
        const char *a = path;
        const char *b = g_names[i];
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (*a == 0 && *b == 0) {
            return i;
        }
    }
    return -1;
}

static void copy_bytes(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
}

static vfs_fd_t *fd_slot(int fd) {
    int index = fd - VFS_DIRECT_FD_FIRST;
    if (index < 0 || index >= VFS_DIRECT_MAX_FDS ||
        !g_fds[index].used) {
        return 0;
    }
    return &g_fds[index];
}

long vfs_read(int pid, int fd, void *buf, unsigned long len) {
    (void)pid;
    vfs_fd_t *slot = fd_slot(fd);
    if (!slot) {
        return -9;
    }
    unsigned long left = g_sizes[slot->file] - slot->off;
    if (len > left) {
        len = left;
    }
    if (len == 0) {
        return 0;
    }
    copy_bytes(buf, g_contents[slot->file] + slot->off, len);
    slot->off += len;
    return (long)len;
}

long vfs_write(int pid, int fd, const void *buf, unsigned long len) {
    (void)pid;
    (void)fd;
    (void)buf;
    (void)len;
    return -1;
}

long vfs_seek(int pid, int fd, long offset, int whence) {
    (void)pid;
    vfs_fd_t *slot = fd_slot(fd);
    if (!slot) {
        return -9;
    }
    long base = whence == 0 ? 0 : (whence == 1 ? (long)slot->off : 0);
    long next = base + offset;
    if (next < 0 || (unsigned long)next > g_sizes[slot->file]) {
        return -22;
    }
    slot->off = (unsigned long)next;
    return next;
}

int vfs_close(int pid, int fd) {
    (void)pid;
    vfs_fd_t *slot = fd_slot(fd);
    if (!slot) {
        return -9;
    }
    slot->used = 0;
    return 0;
}

int vfs_open(int pid, const char *path, int flags) {
    (void)pid;
    (void)flags;
    int file = path_file(path);
    if (file < 0) {
        return -2;
    }
    for (int i = 0; i < VFS_DIRECT_MAX_FDS; i++) {
        if (!g_fds[i].used) {
            g_fds[i].used = 1;
            g_fds[i].file = file;
            g_fds[i].off = 0;
            return VFS_DIRECT_FD_FIRST + i;
        }
    }
    return -12;
}

int vfs_stat(int pid, const char *path, void *out) {
    (void)pid;
    int file = path_file(path);
    if (file < 0 || !out) {
        return -2;
    }
    vfs_stat_compat_t *st = (vfs_stat_compat_t *)out;
    st->type = 1;
    st->size = g_sizes[file];
    return 0;
}

int vfs_fstat(int pid, int fd, void *out) {
    (void)pid;
    vfs_fd_t *slot = fd_slot(fd);
    if (!slot || !out) {
        return -9;
    }
    vfs_stat_compat_t *st = (vfs_stat_compat_t *)out;
    st->type = 1;
    st->size = g_sizes[slot->file];
    return 0;
}

int vfs_chdir(int pid, const char *path) {
    (void)pid;
    if (path && path[0] == '/' && path[1] == 0) {
        return 0;
    }
    return -2;
}

int vfs_getcwd(int pid, char *buf, unsigned long len) {
    (void)pid;
    if (!buf || len < 2) {
        return -22;
    }
    buf[0] = '/';
    buf[1] = 0;
    return 0;
}

int vfs_mkdir(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -95;
}

int vfs_unlink(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -95;
}
