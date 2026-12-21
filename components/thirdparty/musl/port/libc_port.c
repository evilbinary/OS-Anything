/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Small POSIX/libc surface for the musl port that is not covered by the
 * selected upstream musl objects: process ids, exit/atexit, and anonymous
 * memory wrappers.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "libuser.h"

extern void __stdio_exit(void);

static void (*g_atexit[16])(void);
static int g_atexit_count;

int atexit(void (*fn)(void)) {
    if (!fn || g_atexit_count >= 16) {
        return -1;
    }
    g_atexit[g_atexit_count++] = fn;
    return 0;
}

_Noreturn void exit(int status) {
    while (g_atexit_count > 0) {
        void (*fn)(void) = g_atexit[--g_atexit_count];
        if (fn) {
            fn();
        }
    }
    __stdio_exit();
    for (;;) {
        (void)oa_exit(status);
    }
}

_Noreturn void _Exit(int status) {
    for (;;) {
        (void)oa_exit(status);
    }
}

_Noreturn void _exit(int status) {
    _Exit(status);
}

_Noreturn void abort(void) {
    _Exit(134);
}

pid_t getpid(void) {
    long value = oa_getpid();
    return value >= 0 ? (pid_t)value : 1;
}

pid_t gettid(void) {
    long value = oa_gettid();
    return value >= 0 ? (pid_t)value : 1;
}

pid_t getppid(void) {
    return 0;
}

uid_t getuid(void) {
    return 0;
}

uid_t geteuid(void) {
    return 0;
}

gid_t getgid(void) {
    return 0;
}

gid_t getegid(void) {
    return 0;
}

void *mmap(void *start, size_t len, int prot, int flags, int fd,
           off_t off) {
    (void)flags;
    if (len == 0 || start) {
        errno = start ? ENOTSUP : EINVAL;
        return MAP_FAILED;
    }
    long va = oa_mmap_file(fd, (unsigned long)len, (unsigned long)off, prot);
    if (va <= 0) {
        errno = va < 0 ? (int)-va : ENOMEM;
        return MAP_FAILED;
    }
    return (void *)va;
}

int munmap(void *addr, size_t len) {
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    long rc = oa_munmap(addr, (unsigned long)len);
    if (rc == -ENOSYS || rc == -ENOTSUP) {
        return 0;
    }
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int mprotect(void *addr, size_t len, int prot) {
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    long rc = oa_mprotect(addr, (unsigned long)len, prot);
    if (rc == -ENOSYS || rc == -ENOTSUP) {
        return 0;
    }
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int access(const char *path, int mode) {
    (void)mode;
    if (!path) {
        errno = EFAULT;
        return -1;
    }
    oa_stat_t st;
    long rc = oa_stat(path, &st);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int faccessat(int fd, const char *path, int mode, int flags) {
    if (flags != 0) {
        errno = EINVAL;
        return -1;
    }
    if (fd != AT_FDCWD && path && path[0] != '/') {
        errno = ENOTSUP;
        return -1;
    }
    return access(path, mode);
}

int isatty(int fd) {
    if (fd < 0) {
        errno = EBADF;
        return 0;
    }
    return fd <= 2 ? 1 : 0;
}

#define OA_ENV_MAX 16
static char *g_envp[OA_ENV_MAX + 1];
static unsigned char g_env_owned[OA_ENV_MAX + 1];
char **environ = g_envp;

static int env_name_matches(const char *entry, const char *name,
                            size_t name_len) {
    return entry && strncmp(entry, name, name_len) == 0 &&
           entry[name_len] == '=';
}

char *getenv(const char *name) {
    if (!name || !name[0] || strchr(name, '=') != NULL) {
        return NULL;
    }
    size_t n = strlen(name);
    for (int i = 0; i < OA_ENV_MAX && g_envp[i]; i++) {
        if (env_name_matches(g_envp[i], name, n)) {
            return g_envp[i] + n + 1;
        }
    }
    return NULL;
}

static void env_remove_at(int index) {
    if (g_env_owned[index] && g_envp[index]) {
        free(g_envp[index]);
    }
    for (int i = index; i < OA_ENV_MAX && g_envp[i]; i++) {
        g_envp[i] = g_envp[i + 1];
        g_env_owned[i] = g_env_owned[i + 1];
    }
    g_envp[OA_ENV_MAX] = NULL;
    g_env_owned[OA_ENV_MAX] = 0;
}

int setenv(const char *name, const char *value, int overwrite) {
    if (!name || !name[0] || !value || strchr(name, '=') != NULL) {
        errno = EINVAL;
        return -1;
    }
    size_t n = strlen(name);
    int existing = -1;
    int slot = -1;
    for (int i = 0; i < OA_ENV_MAX && g_envp[i]; i++) {
        if (env_name_matches(g_envp[i], name, n)) {
            existing = i;
        }
    }
    if (existing >= 0 && !overwrite) {
        return 0;
    }
    if (existing < 0) {
        int i = 0;
        while (i < OA_ENV_MAX && g_envp[i]) {
            i++;
        }
        if (i >= OA_ENV_MAX) {
            errno = ENOMEM;
            return -1;
        }
        slot = i;
    } else {
        slot = existing;
    }
    size_t vlen = strlen(value);
    char *entry = (char *)malloc(n + 1 + vlen + 1);
    if (!entry) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(entry, name, n);
    entry[n] = '=';
    memcpy(entry + n + 1, value, vlen + 1);
    if (existing >= 0) {
        if (g_env_owned[slot] && g_envp[slot]) {
            free(g_envp[slot]);
        }
        g_envp[slot] = entry;
        g_env_owned[slot] = 1;
    } else {
        g_envp[slot] = entry;
        g_env_owned[slot] = 1;
        g_envp[slot + 1] = NULL;
        g_env_owned[slot + 1] = 0;
    }
    return 0;
}

int unsetenv(const char *name) {
    if (!name || !name[0] || strchr(name, '=') != NULL) {
        errno = EINVAL;
        return -1;
    }
    size_t n = strlen(name);
    int i = 0;
    while (i < OA_ENV_MAX && g_envp[i]) {
        if (env_name_matches(g_envp[i], name, n)) {
            env_remove_at(i);
        } else {
            i++;
        }
    }
    return 0;
}

int putenv(char *string) {
    if (!string) {
        errno = EINVAL;
        return -1;
    }
    char *eq = strchr(string, '=');
    if (!eq) {
        return unsetenv(string);
    }
    size_t n = (size_t)(eq - string);
    int slot = -1;
    int i = 0;
    while (i < OA_ENV_MAX && g_envp[i]) {
        if (env_name_matches(g_envp[i], string, n)) {
            slot = i;
            break;
        }
        i++;
    }
    if (slot < 0) {
        if (i >= OA_ENV_MAX) {
            errno = ENOMEM;
            return -1;
        }
        slot = i;
        g_envp[slot + 1] = NULL;
        g_env_owned[slot + 1] = 0;
    } else if (g_env_owned[slot] && g_envp[slot]) {
        free(g_envp[slot]);
    }
    g_envp[slot] = string;
    g_env_owned[slot] = 0;
    return 0;
}

int clearenv(void) {
    for (int i = 0; i < OA_ENV_MAX; i++) {
        if (g_env_owned[i] && g_envp[i]) {
            free(g_envp[i]);
        }
        g_envp[i] = NULL;
        g_env_owned[i] = 0;
    }
    g_envp[OA_ENV_MAX] = NULL;
    return 0;
}
