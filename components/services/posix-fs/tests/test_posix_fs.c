/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Host unit test for posix.fs.v1 large read/write chunking.  It verifies
 * regular-file syscalls loop over the kernel bounce buffer and console
 * writes do not truncate at 128 bytes.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "posix_core.h"
#include "posix_fs.h"
#include "posix_pipe.h"
#include "posix_signal.h"
#include "process.h"
#include "serial.h"
#include "usercopy.h"
#include "vfs.h"

static int g_failures;
static oa_posix_proc_t g_proc;
static unsigned char g_file[4096];
static unsigned long g_file_size;
static unsigned long g_file_pos;
static char g_console[4096];
static unsigned long g_console_len;
static unsigned char *g_user;

#if defined(_WIN32)
#define FAKE_USER_BASE ((void *)0x10000000UL)
#define FAKE_USER_SIZE 65536U
static int fake_user_init(void) {
    g_user = (unsigned char *)VirtualAlloc(
        FAKE_USER_BASE, FAKE_USER_SIZE, MEM_RESERVE | MEM_COMMIT,
        PAGE_READWRITE);
    return g_user != 0;
}
#else
static unsigned char g_user_buf[65536] __attribute__((aligned(4096)));
static int fake_user_init(void) {
    g_user = g_user_buf;
    return 1;
}
#endif

static long user_addr(unsigned long offset) {
    return (long)(uintptr_t)(g_user + offset);
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

int user_range_ok(const void *ptr, unsigned long len) {
    (void)ptr;
    (void)len;
    return 1;
}

int copy_from_user(void *dst, const void *src, unsigned long len) {
    if (!dst || (!src && len != 0)) {
        return -14;
    }
    if (len != 0) {
        memcpy(dst, src, len);
    }
    return 0;
}

int copy_to_user(void *dst, const void *src, unsigned long len) {
    if (!dst || (!src && len != 0)) {
        return -14;
    }
    if (len != 0) {
        memcpy(dst, src, len);
    }
    return 0;
}

int process_current(void) {
    return 1;
}

oa_posix_proc_t *posix_core_state(int pid, int create) {
    (void)create;
    return pid == 1 ? &g_proc : 0;
}

int posix_core_pid_valid(int pid) {
    return pid == 1;
}

int posix_core_copy_path(char *dst, unsigned long size, long ptr) {
    (void)dst;
    (void)size;
    (void)ptr;
    return -22;
}

int posix_signal_send(int pid, int sig) {
    (void)pid;
    (void)sig;
    return 0;
}

int posix_pipe_is_fd(int fd) {
    return fd == 20 || fd == 21;
}

int posix_pipe_is_open(int pid, int fd) {
    (void)pid;
    return posix_pipe_is_fd(fd);
}

int posix_pipe_dup(int dst_pid, int src_pid, int src) {
    (void)dst_pid;
    (void)src_pid;
    (void)src;
    return -22;
}

int posix_pipe_dup2(int pid, int src, int dst) {
    (void)pid;
    (void)src;
    (void)dst;
    return -22;
}

long posix_pipe_read(int pid, int fd, void *buf, unsigned long len) {
    (void)pid;
    (void)fd;
    (void)buf;
    (void)len;
    return -11;
}

long posix_pipe_write(int pid, int fd, const void *buf, unsigned long len) {
    (void)pid;
    (void)fd;
    (void)buf;
    (void)len;
    return -11;
}

long posix_pipe_block_read(int pid, int fd, long user_buf,
                           unsigned long len) {
    (void)pid;
    (void)fd;
    (void)user_buf;
    (void)len;
    return -11;
}

long posix_pipe_block_write(int pid, int fd, const void *buf,
                            unsigned long len) {
    (void)pid;
    (void)fd;
    (void)buf;
    (void)len;
    return -11;
}

void posix_pipe_close(int pid, int fd) {
    (void)pid;
    (void)fd;
}

int serial_getc(void) {
    return -1;
}

void serial_putc(char c) {
    if (g_console_len < sizeof(g_console)) {
        g_console[g_console_len++] = c;
    }
}

int vfs_init(void) {
    return 0;
}

int vfs_process_cleanup(int pid) {
    (void)pid;
    return 0;
}

int vfs_open(int pid, const char *path, int flags) {
    (void)pid;
    (void)path;
    (void)flags;
    return -22;
}

long vfs_read(int pid, int fd, void *buf, unsigned long len) {
    if (pid != 1 || fd != 3) {
        return -9;
    }
    if (g_file_pos >= g_file_size) {
        return 0;
    }
    unsigned long n = g_file_size - g_file_pos;
    if (n > len) {
        n = len;
    }
    memcpy(buf, g_file + g_file_pos, n);
    g_file_pos += n;
    return (long)n;
}

long vfs_write(int pid, int fd, const void *buf, unsigned long len) {
    if (pid != 1 || fd != 3) {
        return -9;
    }
    if (g_file_pos >= sizeof(g_file)) {
        return -28;
    }
    unsigned long n = sizeof(g_file) - g_file_pos;
    if (n > len) {
        n = len;
    }
    memcpy(g_file + g_file_pos, buf, n);
    g_file_pos += n;
    if (g_file_pos > g_file_size) {
        g_file_size = g_file_pos;
    }
    return (long)n;
}

int vfs_close(int pid, int fd) {
    (void)pid;
    (void)fd;
    return 0;
}

long vfs_seek(int pid, int fd, long offset, int whence) {
    (void)pid;
    (void)fd;
    (void)offset;
    (void)whence;
    return -22;
}

int vfs_unlink(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -22;
}

int vfs_mkdir(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -22;
}

int vfs_stat(int pid, const char *path, oa_vfs_stat_t *out) {
    (void)pid;
    (void)path;
    (void)out;
    return -22;
}

long vfs_readdir(int pid, int fd, oa_vfs_dirent_t *out) {
    (void)pid;
    (void)fd;
    (void)out;
    return -22;
}

int vfs_rmdir(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -22;
}

int vfs_chdir(int pid, const char *path) {
    (void)pid;
    (void)path;
    return -22;
}

int vfs_getcwd(int pid, char *buf, unsigned long len) {
    (void)pid;
    (void)buf;
    (void)len;
    return -22;
}

int vfs_dup(int src_pid, int dst_pid, int fd) {
    (void)src_pid;
    (void)dst_pid;
    (void)fd;
    return -22;
}

int vfs_dup2(int pid, int src, int dst) {
    (void)pid;
    (void)src;
    (void)dst;
    return -22;
}

int vfs_fd_valid(int pid, int fd) {
    (void)pid;
    return fd == 3;
}

int vfs_fstat(int pid, int fd, oa_vfs_stat_t *out) {
    (void)pid;
    (void)fd;
    (void)out;
    return -22;
}

int main(void) {
    memset(&g_proc, 0, sizeof(g_proc));
    for (int i = 0; i < 3; i++) {
        g_proc.redirect[i] = -1;
    }
    if (!fake_user_init()) {
        fprintf(stderr, "FAIL fake_user_init\n");
        return 1;
    }
    unsigned char *payload = g_user;
    unsigned char *out = g_user + 4096;
    for (unsigned long i = 0; i < 783; i++) {
        payload[i] = (unsigned char)('A' + (i % 26));
    }

    long wrote = posix_fs_write(3, user_addr(0), 783, 0, 0, 0);
    CHECK(wrote == 783);
    CHECK(g_file_size == 783);
    CHECK(memcmp(g_file, payload, 783) == 0);

    memset(out, 0, 4096);
    g_file_pos = 0;
    long read = posix_fs_read(3, user_addr(4096), 4096, 0, 0, 0);
    CHECK(read == 783);
    CHECK(memcmp(out, payload, 783) == 0);

    long eof = posix_fs_read(3, user_addr(4096), 4096, 0, 0, 0);
    CHECK(eof == 0);

    long console = posix_fs_write(1, user_addr(0), 783, 0, 0, 0);
    CHECK(console == 783);
    CHECK(g_console_len == 783);
    CHECK(memcmp(g_console, payload, 783) == 0);

    CHECK(posix_fs_read(3, user_addr(4096), -1, 0, 0, 0) == -22);
    CHECK(posix_fs_write(3, user_addr(0), -1, 0, 0, 0) == -22);

    if (g_failures != 0) {
        fprintf(stderr, "posix-fs unit test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("posix-fs unit test: ok (783-byte read/write and console)\n");
    return 0;
}
