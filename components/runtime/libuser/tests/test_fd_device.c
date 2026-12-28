/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Host unit test for libuser virtual device descriptors.
 */

#include <stdio.h>
#include <string.h>

#include "libuser.h"
#include "libuser_fd.h"

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "check failed at line %d: %s\n", __LINE__,       \
                    #cond);                                                  \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static int g_backend_opens;

static long backend_open(const char *path, int flags, int mode) {
    (void)flags;
    (void)mode;
    if (path && strcmp(path, "/dev/other") == 0) {
        g_backend_opens++;
    }
    return -19;
}

const oa_fd_ops_t oa_backend_fd_ops = {
    .open = backend_open,
};

long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return -95;
}

long oa_munmap(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return -22;
}

long oa_mprotect(void *addr, unsigned long len, int prot) {
    (void)addr;
    (void)len;
    (void)prot;
    return 0;
}

long oa_getpid(void) {
    return 1;
}

long oa_kill(long pid, long sig) {
    (void)pid;
    (void)sig;
    return 0;
}

long oa_sleep_ms(unsigned long ms) {
    (void)ms;
    return 0;
}

long long oa_clock_ms_for(int clockid) {
    (void)clockid;
    return 0;
}

int oa_sig_pending_for(unsigned long mask) {
    (void)mask;
    return 0;
}

int oa_sig_accept(unsigned long mask, oa_siginfo_t *info) {
    (void)mask;
    (void)info;
    return 0;
}

static int g_handle = 0x1234;
static int g_opens;
static int g_closes;
static int g_ioctls;
static int g_mmaps;
static int g_munmaps;
static const char *g_last_path;
static int g_last_flags;
static unsigned long g_last_request;
static void *g_last_arg;
static unsigned long g_last_len;
static long long g_last_off;

static int mock_open(const char *path, int flags, void **handle) {
    if (!path || !handle || strcmp(path, "/dev/other") == 0) {
        return -19;
    }
    *handle = &g_handle;
    g_opens++;
    g_last_path = path;
    g_last_flags = flags;
    return 0;
}

static void mock_close(void *handle) {
    if (handle == &g_handle) {
        g_closes++;
    }
}

static long mock_ioctl(void *handle, unsigned long request, void *arg) {
    if (handle != &g_handle) {
        return -22;
    }
    g_ioctls++;
    g_last_request = request;
    g_last_arg = arg;
    return request == 0x10ul ? 0 : -95;
}

static long mock_mmap(void *handle, unsigned long len, int prot, int flags,
                      long long off) {
    (void)handle;
    (void)prot;
    (void)flags;
    if (len != 4096ul || off != 0x100000000LL) {
        return -22;
    }
    g_mmaps++;
    g_last_len = len;
    g_last_off = off;
    return 0x40000000l;
}

static long mock_munmap(void *handle, void *addr, unsigned long len) {
    if (handle != &g_handle || addr != (void *)0x40000000l ||
        len != 4096ul) {
        return -22;
    }
    g_munmaps++;
    return 0;
}

static const oa_fd_device_ops_t g_mock_ops = {
    .open = mock_open,
    .close = mock_close,
    .ioctl = mock_ioctl,
    .mmap = mock_mmap,
    .munmap = mock_munmap,
};

static const oa_fd_device_ops_t g_other_ops = {
    .open = mock_open,
};

static int test_device_fd(void) {
    CHECK(oa_fd_device_register(0, &g_mock_ops) == -22);
    CHECK(oa_fd_device_register("/dev/mock/", 0) == -22);
    CHECK(oa_fd_device_register("/dev/mock/", &g_mock_ops) == 0);
    CHECK(oa_fd_device_register("/dev/mock/", &g_mock_ops) == 0);
    CHECK(oa_fd_device_register("/dev/mock/", &g_other_ops) == -17);

    CHECK(oa_open("/dev/other", 0, 0) == -19);
    CHECK(g_backend_opens == 1);
    CHECK(g_opens == 0);
    long out = oa_open("/dev/mock/x", 3, 0);
    CHECK(out >= OA_FD_BACKEND_MAX && out < OA_FD_MAX);
    int fd = (int)out;
    CHECK(g_opens == 1);
    CHECK(g_last_path && strcmp(g_last_path, "/dev/mock/x") == 0);
    CHECK(g_last_flags == 3);

    CHECK(oa_fd_device_handle(fd, &g_mock_ops) == &g_handle);
    CHECK(oa_fd_device_handle(fd, &g_other_ops) == 0);
    CHECK(oa_fd_device_handle(3, &g_mock_ops) == 0);

    oa_stat_t st;
    CHECK(oa_fstat(fd, &st) == 0);
    CHECK(oa_ioctl(-1, 0x10ul, 0) == -9);
    CHECK(oa_ioctl(3, 0x10ul, 0) == -25);
    void *arg = &g_mock_ops;
    CHECK(oa_ioctl(fd, 0x10ul, arg) == 0);
    CHECK(g_ioctls == 1 && g_last_request == 0x10ul && g_last_arg == arg);
    CHECK(oa_ioctl(fd, 0x11ul, 0) == -95);
    CHECK(g_ioctls == 2);

    long addr = oa_mmap_ex(0, 4096ul, OA_PROT_READ | OA_PROT_WRITE,
                           OA_MAP_SHARED, fd, 0x100000000LL);
    CHECK(addr == 0x40000000l);
    CHECK(g_mmaps == 1 && g_last_len == 4096ul &&
          g_last_off == 0x100000000LL);
    CHECK(oa_mmap_ex(0, 4096ul, 0, 0, fd, 0) == -22);

    CHECK(oa_munmap_ex((void *)0x40000000l, 4096ul) == 0);
    CHECK(g_munmaps == 1);
    CHECK(oa_munmap_ex((void *)0x40000000l, 4096ul) == -22);

    CHECK(oa_mmap_ex(0, 4096ul, OA_PROT_READ | OA_PROT_WRITE,
                     OA_MAP_SHARED, fd, 0x100000000LL) == 0x40000000l);
    long dupfd = oa_dup(fd);
    CHECK(dupfd >= OA_FD_BACKEND_MAX && dupfd < OA_FD_MAX);
    CHECK(g_opens == 1);
    CHECK(oa_fd_device_handle((int)dupfd, &g_mock_ops) == &g_handle);
    CHECK(oa_ioctl((int)dupfd, 0x10ul, arg) == 0);
    CHECK(oa_close((int)dupfd) == 0);
    CHECK(g_closes == 0);
    CHECK(oa_close(fd) == 0);
    CHECK(g_closes == 1);
    CHECK(oa_fd_device_handle(fd, &g_mock_ops) == 0);
    CHECK(oa_close(fd) == -9);
    CHECK(oa_munmap_ex((void *)0x40000000l, 4096ul) == -22);
    CHECK(g_munmaps == 1);
    return 0;
}

int main(void) {
    if (test_device_fd() != 0) {
        return 1;
    }
    puts("libuser fd device tests: ok");
    return 0;
}
