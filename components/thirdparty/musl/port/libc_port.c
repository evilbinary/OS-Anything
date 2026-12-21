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
#include <sys/utsname.h>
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

#define OA_FILE_MAP_MAX 8

typedef struct {
    int used;
    void *addr;
    size_t len;
    int fd;
    off_t off;
    size_t write_len;
    int shared;
} oa_file_map_t;

static oa_file_map_t g_file_maps[OA_FILE_MAP_MAX];

static int oa_file_map_flush(oa_file_map_t *m) {
    if (!m || !m->used || !m->shared || m->write_len == 0) {
        return 0;
    }
    long saved = oa_lseek(m->fd, 0, SEEK_CUR);
    if (saved < 0) {
        return (int)saved;
    }
    long pos = oa_lseek(m->fd, (long)m->off, SEEK_SET);
    if (pos < 0) {
        (void)oa_lseek(m->fd, saved, SEEK_SET);
        return (int)pos;
    }
    const unsigned char *src = (const unsigned char *)m->addr;
    size_t done = 0;
    int result = 0;
    while (done < m->write_len) {
        long n = oa_write(m->fd, src + done,
                          (unsigned long)(m->write_len - done));
        if (n <= 0) {
            result = n < 0 ? (int)n : -5;
            break;
        }
        done += (size_t)n;
    }
    (void)oa_lseek(m->fd, saved, SEEK_SET);
    return result;
}

static void oa_file_map_remove(void *addr, size_t len) {
    for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
        oa_file_map_t *m = &g_file_maps[i];
        if (!m->used) {
            continue;
        }
        unsigned long base = (unsigned long)m->addr;
        unsigned long end = base + (unsigned long)m->len;
        unsigned long qbase = (unsigned long)addr;
        unsigned long qend = qbase + (unsigned long)len;
        if (qend > base && qbase < end) {
            if (qbase <= base && qend >= end) {
                (void)oa_file_map_flush(m);
                m->used = 0;
            }
        }
    }
}

void *mmap(void *start, size_t len, int prot, int flags, int fd,
           off_t off) {
    if (len == 0 || start) {
        errno = start ? ENOTSUP : EINVAL;
        return MAP_FAILED;
    }
    if (fd >= 0) {
        if (off < 0 || ((unsigned long)off & 4095UL) != 0) {
            errno = EINVAL;
            return MAP_FAILED;
        }
        int shared = (flags & MAP_SHARED) != 0;
        long va = oa_mmap_file(-1, (unsigned long)len, 0,
                               PROT_READ | PROT_WRITE);
        if (va <= 0) {
            errno = va < 0 ? (int)-va : ENOMEM;
            return MAP_FAILED;
        }
        long saved = oa_lseek(fd, 0, SEEK_CUR);
        if (saved < 0) {
            (void)oa_munmap((void *)va, (unsigned long)len);
            errno = (int)-saved;
            return MAP_FAILED;
        }
        oa_stat_t st;
        unsigned long fsize = 0;
        if (oa_fstat(fd, &st) >= 0) {
            fsize = st.size;
        }
        long pos = oa_lseek(fd, (long)off, SEEK_SET);
        if (pos < 0) {
            (void)oa_lseek(fd, saved, SEEK_SET);
            (void)oa_munmap((void *)va, (unsigned long)len);
            errno = (int)-pos;
            return MAP_FAILED;
        }
        unsigned char *dst = (unsigned char *)va;
        size_t done = 0;
        while (done < len) {
            long n = oa_read(fd, dst + done,
                             (unsigned long)(len - done));
            if (n < 0) {
                (void)oa_lseek(fd, saved, SEEK_SET);
                (void)oa_munmap((void *)va, (unsigned long)len);
                errno = (int)-n;
                return MAP_FAILED;
            }
            if (n == 0) {
                break;
            }
            done += (size_t)n;
        }
        (void)oa_lseek(fd, saved, SEEK_SET);
        if (shared) {
            for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
                if (!g_file_maps[i].used) {
                    oa_file_map_t *m = &g_file_maps[i];
                    m->used = 1;
                    m->addr = (void *)va;
                    m->len = len;
                    m->fd = fd;
                    m->off = off;
                    m->shared = 1;
                    unsigned long uoff = (unsigned long)off;
                    size_t avail = fsize > uoff ? (size_t)(fsize - uoff) : 0;
                    m->write_len = len < avail ? len : avail;
                    break;
                }
            }
        }
        if (prot != (PROT_READ | PROT_WRITE)) {
            long prc = oa_mprotect((void *)va, (unsigned long)len, prot);
            if (prc < 0 && prc != -ENOSYS && prc != -ENOTSUP) {
                oa_file_map_remove((void *)va, len);
                (void)oa_munmap((void *)va, (unsigned long)len);
                errno = (int)-prc;
                return MAP_FAILED;
            }
        }
        return (void *)va;
    }
    long va = oa_mmap_file(fd, (unsigned long)len, (unsigned long)off, prot);
    if (va <= 0) {
        errno = va < 0 ? (int)-va : ENOMEM;
        return MAP_FAILED;
    }
    return (void *)va;
}

int msync(void *addr, size_t len, int flags) {
    (void)flags;
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    int rc = 0;
    unsigned long qbase = (unsigned long)addr;
    unsigned long qend = qbase + (unsigned long)len;
    for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
        oa_file_map_t *m = &g_file_maps[i];
        if (!m->used) {
            continue;
        }
        unsigned long base = (unsigned long)m->addr;
        unsigned long end = base + (unsigned long)m->len;
        if (qend > base && qbase < end) {
            int frc = oa_file_map_flush(m);
            if (frc < 0 && rc == 0) {
                rc = frc;
            }
        }
    }
    if (rc < 0) {
        errno = -rc;
        return -1;
    }
    return 0;
}

int munmap(void *addr, size_t len) {
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    oa_file_map_remove(addr, len);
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

static void copy_text(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    size_t i = 0;
    while (src && src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

int uname(struct utsname *buf) {
    if (!buf) {
        errno = EFAULT;
        return -1;
    }
    memset(buf, 0, sizeof(*buf));
    copy_text(buf->sysname, sizeof(buf->sysname), "OS-Anything");
    copy_text(buf->nodename, sizeof(buf->nodename), "oa");
    copy_text(buf->release, sizeof(buf->release), "0.1");
    copy_text(buf->version, sizeof(buf->version), "0.1");
#if defined(__aarch64__)
    copy_text(buf->machine, sizeof(buf->machine), "aarch64");
#elif defined(__arm__)
    copy_text(buf->machine, sizeof(buf->machine), "arm");
#else
    copy_text(buf->machine, sizeof(buf->machine), "unknown");
#endif
    return 0;
}

static mode_t g_umask = 022;
mode_t umask(mode_t mask) {
    mode_t old = g_umask;
    g_umask = mask & 0777;
    return old;
}

int chmod(const char *path, mode_t mode) {
    (void)path;
    (void)mode;
    return 0;
}

int fchmod(int fd, mode_t mode) {
    (void)fd;
    (void)mode;
    return 0;
}

int fchmodat(int fd, const char *path, mode_t mode, int flags) {
    (void)fd;
    (void)path;
    (void)mode;
    (void)flags;
    return 0;
}

int chown(const char *path, uid_t owner, gid_t group) {
    (void)path;
    (void)owner;
    (void)group;
    return 0;
}

int fchown(int fd, uid_t owner, gid_t group) {
    (void)fd;
    (void)owner;
    (void)group;
    return 0;
}

int lchown(const char *path, uid_t owner, gid_t group) {
    (void)path;
    (void)owner;
    (void)group;
    return 0;
}

int fchownat(int fd, const char *path, uid_t owner, gid_t group, int flags) {
    (void)fd;
    (void)path;
    (void)owner;
    (void)group;
    (void)flags;
    return 0;
}

long sysconf(int name) {
    switch (name) {
#ifdef _SC_PAGESIZE
    case _SC_PAGESIZE:
        return 4096;
#endif
#ifdef _SC_CLK_TCK
    case _SC_CLK_TCK:
        return 1000;
#endif
#ifdef _SC_NPROCESSORS_ONLN
    case _SC_NPROCESSORS_ONLN:
#endif
#ifdef _SC_NPROCESSORS_CONF
    case _SC_NPROCESSORS_CONF:
#endif
        return 1;
#ifdef _SC_OPEN_MAX
    case _SC_OPEN_MAX:
        return 16;
#endif
    default:
        errno = EINVAL;
        return -1;
    }
}

int getpagesize(void) {
    return 4096;
}

int pipe(int fds[2]) {
    if (!fds) {
        errno = EFAULT;
        return -1;
    }
    long rc = oa_pipe(fds);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int pipe2(int fds[2], int flags) {
    if (flags & ~(O_CLOEXEC | O_NONBLOCK)) {
        errno = EINVAL;
        return -1;
    }
    return pipe(fds);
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
