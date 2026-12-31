/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Small POSIX compatibility entry points used by the Open POSIX test suite
 * that the upstream musl 1.2.5 source tree does not provide on its own.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <sched.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include "musl_internal.h"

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
        return 1;
    }
    if (strncmp(command, "gencat ", 7) == 0) {
        const char *p = command + 7;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        char out[128];
        int oi = 0;
        while (*p && *p != ' ' && *p != '\t' && oi < (int)sizeof(out) - 1) {
            out[oi++] = *p++;
        }
        out[oi] = 0;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        char in[128];
        int ii = 0;
        while (*p && *p != ' ' && *p != '\t' && ii < (int)sizeof(in) - 1) {
            in[ii++] = *p++;
        }
        in[ii] = 0;
        if (oi > 0 && ii > 0 && musl_gencat_build(out, in) == 0) {
            return 0;
        }
        return 1 << 8;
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

#define OA_ATTR_CEILING_SLOTS 32
typedef struct {
    const void *key;
    int ceiling;
} oa_attr_ceiling_entry_t;
static oa_attr_ceiling_entry_t
    g_attr_ceilings[OA_ATTR_CEILING_SLOTS];

static int oa_attr_ceiling_get(const void *key, int *ceiling) {
    if (!key || !ceiling) {
        return -1;
    }
    for (int i = 0; i < OA_ATTR_CEILING_SLOTS; i++) {
        if (g_attr_ceilings[i].key == key) {
            *ceiling = g_attr_ceilings[i].ceiling;
            return 0;
        }
    }
    return -1;
}

static void oa_attr_ceiling_set(const void *key, int ceiling) {
    if (!key) {
        return;
    }
    for (int i = 0; i < OA_ATTR_CEILING_SLOTS; i++) {
        if (g_attr_ceilings[i].key == key) {
            g_attr_ceilings[i].ceiling = ceiling;
            return;
        }
    }
    for (int i = 0; i < OA_ATTR_CEILING_SLOTS; i++) {
        if (!g_attr_ceilings[i].key) {
            g_attr_ceilings[i].key = key;
            g_attr_ceilings[i].ceiling = ceiling;
            return;
        }
    }
    g_attr_ceilings[0].key = key;
    g_attr_ceilings[0].ceiling = ceiling;
}

int pthread_mutexattr_getprioceiling(const pthread_mutexattr_t *attr,
                                     int *prioceiling) {
    if (!attr || !prioceiling) {
        return EINVAL;
    }
    int c = 0;
    if (oa_attr_ceiling_get(attr, &c) != 0 || c <= 0) {
        c = sched_get_priority_min(SCHED_FIFO);
    }
    *prioceiling = c;
    return 0;
}

int pthread_mutexattr_setprioceiling(pthread_mutexattr_t *attr,
                                     int prioceiling) {
    if (!attr) {
        return EINVAL;
    }
    int minp = sched_get_priority_min(SCHED_FIFO);
    int maxp = sched_get_priority_max(SCHED_FIFO);
    if (prioceiling < minp || prioceiling > maxp) {
        return EINVAL;
    }
    oa_attr_ceiling_set(attr, prioceiling);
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
