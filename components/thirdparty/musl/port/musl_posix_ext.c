/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Small POSIX compatibility entry points used by the Open POSIX test suite
 * that the upstream musl 1.2.5 source tree does not provide on its own.
 */

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <sched.h>
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef MREMAP_FIXED
#define MREMAP_FIXED 0x2
#endif

void *__mremap(void *old_address, size_t old_size, size_t new_size,
               int flags, ...);

void *mremap(void *old_address, size_t old_size, size_t new_size,
             int flags, ...) {
    va_list ap;
    void *new_address = 0;
    va_start(ap, flags);
    if (flags & MREMAP_FIXED) {
        new_address = va_arg(ap, void *);
    }
    va_end(ap);
    return __mremap(old_address, old_size, new_size, flags, new_address);
}

int system(const char *command) {
    if (!command) {
        return access("/bin/sh", X_OK) == 0;
    }
    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", command, (char *)0);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return status;
}

int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t *attr, int kind) {
    (void)attr;
    (void)kind;
    return 0;
}

int pthread_mutexattr_getprioceiling(const pthread_mutexattr_t *attr,
                                     int *prioceiling) {
    (void)attr;
    if (!prioceiling) {
        return EINVAL;
    }
    *prioceiling = sched_get_priority_min(SCHED_FIFO);
    return 0;
}

int pthread_mutexattr_setprioceiling(pthread_mutexattr_t *attr,
                                     int prioceiling) {
    (void)attr;
    (void)prioceiling;
    return 0;
}

int sched_setscheduler(pid_t pid, int policy,
                       const struct sched_param *param) {
    return (int)syscall(SYS_sched_setscheduler, pid, policy, param);
}

int sched_getscheduler(pid_t pid) {
    return (int)syscall(SYS_sched_getscheduler, pid);
}

int sched_setparam(pid_t pid, const struct sched_param *param) {
    return (int)syscall(SYS_sched_setparam, pid, param);
}

int sched_getparam(pid_t pid, struct sched_param *param) {
    return (int)syscall(SYS_sched_getparam, pid, param);
}
