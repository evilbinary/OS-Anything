/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * libuser direct backend: unikernel apps run in the kernel address space and
 * call kernel services directly.  Unsupported POSIX operations return
 * -ENOSYS instead of pretending to work.
 */

#include "libuser.h"
#include "serial.h"

#define OA_DIRECT_ENOSYS (-95)
#define OA_DIRECT_EBADF (-9)

long oa_write(int fd, const void *buf, unsigned long len) {
    if (fd != 1 && fd != 2) {
        return OA_DIRECT_EBADF;
    }
    const char *p = (const char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        oa_serial_putc(p[i]);
    }
    return (long)len;
}

long oa_read(int fd, void *buf, unsigned long len) {
    (void)fd;
    (void)buf;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_pipe(int fds[2]) {
    (void)fds;
    return OA_DIRECT_ENOSYS;
}

long oa_fork(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_mmap(unsigned long len) {
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot) {
    (void)fd;
    (void)len;
    (void)off;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_munmap(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_kill(long pid, long sig) {
    (void)pid;
    (void)sig;
    return OA_DIRECT_ENOSYS;
}

long oa_dup(int fd) {
    (void)fd;
    return OA_DIRECT_ENOSYS;
}

long oa_dup2(int oldfd, int newfd) {
    (void)oldfd;
    (void)newfd;
    return OA_DIRECT_ENOSYS;
}

long oa_wait_nohang(long pid) {
    (void)pid;
    return OA_DIRECT_ENOSYS;
}

long oa_signal(int sig, oa_sighandler_t handler) {
    (void)sig;
    (void)handler;
    return OA_DIRECT_ENOSYS;
}

long oa_sigprocmask(int how, unsigned int mask) {
    (void)how;
    (void)mask;
    return OA_DIRECT_ENOSYS;
}

long oa_mprotect(void *addr, unsigned long len, int prot) {
    (void)addr;
    (void)len;
    (void)prot;
    return OA_DIRECT_ENOSYS;
}

long oa_msync(void *addr, unsigned long len) {
    (void)addr;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_fstat(int fd, oa_stat_t *st) {
    (void)fd;
    (void)st;
    return OA_DIRECT_ENOSYS;
}

long oa_getcpu(void) {
    return 0;
}

long oa_setaffinity(int pid, int cpu) {
    (void)pid;
    (void)cpu;
    return OA_DIRECT_ENOSYS;
}

long oa_ps(char *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return OA_DIRECT_ENOSYS;
}

long oa_poweroff(void) {
    return OA_DIRECT_ENOSYS;
}

long oa_read_line(char *buf, int max) {
    (void)buf;
    (void)max;
    return OA_DIRECT_ENOSYS;
}
