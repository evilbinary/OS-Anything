/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "posix.h"
#include "syscall.h"
#include "process.h"
#include "aspace.h"
#include "pmm.h"
#include "serial.h"
#include "cpu.h"
#include "vfs.h"
#include "usercopy.h"

#define SYS_WRITE 1
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_CLOSE 5
#define SYS_WAIT 7
#define SYS_LSEEK 8
#define SYS_MMAP 9
#define SYS_UNLINK 10
#define SYS_MKDIR 11
#define SYS_STAT 12
#define SYS_GETDENTS 13
#define SYS_RMDIR 14
#define SYS_CHDIR 15
#define SYS_GETCWD 16
#define SYS_GETPID 39
#define SYS_SPAWN 40
#define SYS_EXECVE 41
#define SYS_EXIT 60

extern int oa_kernel_spawn(const char *path, const char *const argv[], const char *const envp[]);
extern int oa_kernel_execve(const char *path, const char *const argv[], const char *const envp[]);

static unsigned long g_mmap_next = 0x48600000UL;

static int copy_path(char *dst, unsigned long size, long ptr) {
    if (!ptr || size == 0) {
        return -22;
    }
    if (copy_from_user(dst, (const void *)ptr, size - 1) != 0) {
        return -14;
    }
    dst[size - 1] = 0;
    return 0;
}

static long posix_open(long path, long flags, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_open(process_current(), pathbuf, (int)flags);
}

static long posix_read(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kbuf[128];
    unsigned long n = (unsigned long)len;
    if (n > sizeof(kbuf)) {
        n = sizeof(kbuf);
    }
    if (n == 0) {
        return 0;
    }
    if (fd == 0) {
        unsigned long i = 0;
        while (i < n) {
            int c = serial_getc();
            if (c < 0) {
                break;
            }
            kbuf[i++] = (char)c;
            if (c == '\n') {
                break;
            }
        }
        if (i == 0) {
            return -11;
        }
        if (copy_to_user((void *)buf, kbuf, i) != 0) {
            return -14;
        }
        return (long)i;
    }
    long read = vfs_read(process_current(), (int)fd, kbuf, n);
    if (read < 0) {
        return read;
    }
    if (copy_to_user((void *)buf, kbuf, (unsigned long)read) != 0) {
        return -14;
    }
    return read;
}

static long posix_close(long fd, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return vfs_close(process_current(), (int)fd);
}

static long posix_lseek(long fd, long offset, long whence, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    return vfs_seek(process_current(), (int)fd, offset, (int)whence);
}

static long posix_unlink(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_unlink(process_current(), pathbuf);
}

static long posix_mkdir(long path, long mode, long a2, long a3, long a4, long a5) {
    (void)mode;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_mkdir(process_current(), pathbuf);
}

static long posix_stat(long path, long out, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    oa_vfs_stat_t st;
    rc = vfs_stat(process_current(), pathbuf, &st);
    if (rc < 0) {
        return rc;
    }
    if (copy_to_user((void *)out, &st, sizeof(st)) != 0) {
        return -14;
    }
    return 0;
}

static long posix_getdents(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len <= 0 || (unsigned long)len < sizeof(oa_vfs_dirent_t)) {
        return -22;
    }
    int pid = process_current();
    unsigned long total = 0;
    while (total + sizeof(oa_vfs_dirent_t) <= (unsigned long)len) {
        oa_vfs_dirent_t de;
        long rc = vfs_readdir(pid, (int)fd, &de);
        if (rc < 0) {
            return total > 0 ? (long)total : rc;
        }
        if (rc == 0) {
            break;
        }
        if (copy_to_user((void *)(buf + (long)total), &de, sizeof(de)) != 0) {
            return total > 0 ? (long)total : -14;
        }
        total += sizeof(de);
    }
    return (long)total;
}

static long posix_rmdir(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_rmdir(process_current(), pathbuf);
}

static long posix_chdir(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_chdir(process_current(), pathbuf);
}

static long posix_getcwd(long buf, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return -22;
    }
    char kbuf[256];
    unsigned long n = (unsigned long)len;
    if (n > sizeof(kbuf)) {
        n = sizeof(kbuf);
    }
    int rc = vfs_getcwd(process_current(), kbuf, n);
    if (rc < 0) {
        return rc;
    }
    unsigned long out = 0;
    while (kbuf[out]) {
        out++;
    }
    if (copy_to_user((void *)buf, kbuf, out + 1) != 0) {
        return -14;
    }
    return 0;
}

static long posix_write(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kbuf[128];
    if (!buf) {
        return -22;
    }
    unsigned long n = (unsigned long)len;
    if (n > sizeof(kbuf)) {
        n = sizeof(kbuf);
    }
    if (copy_from_user(kbuf, (const void *)buf, n) != 0) {
        return -14;
    }
    if (fd == 1 || fd == 2) {
        for (unsigned long i = 0; i < n; i++) {
            serial_putc(kbuf[i]);
        }
        return (long)n;
    }
    return vfs_write(process_current(), (int)fd, kbuf, n);
}

static long posix_mmap(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *page = pmm_alloc();
    if (!page) {
        return -1;
    }
    unsigned long va = g_mmap_next;
    g_mmap_next += 4096;
    if (aspace_map(aspace_current(), va, (unsigned long)page, 4096, 0) != 0) {
        pmm_free(page);
        return -1;
    }
    return (long)va;
}

static long posix_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return process_current();
}

static long posix_wait(long pid, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int code = 0;
    int child = process_try_wait((int)pid, &code);
    if (child > 0) {
        return code;
    }
    if (child == -11) {
        int current = process_current();
        process_block(current, (int)pid);
        int next = process_next_runnable(current);
        if (next > 0) {
            process_set_current(next);
            aspace_switch(process_aspace(next));
            syscall_set_switch_frame(process_frame(next));
            return 0;
        }
        cpu_halt();
    }
    return child;
}

static long posix_spawn(long path, long argv, long envp, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return oa_kernel_spawn(pathbuf,
                           (const char *const *)argv,
                           (const char *const *)envp);
}

static long posix_execve(long path, long argv, long envp, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return oa_kernel_execve(pathbuf,
                            (const char *const *)argv,
                            (const char *const *)envp);
}

static long posix_exit(long status, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();

    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] exit code ");
    serial_putu((unsigned long long)status);
    serial_putc('\n');
    oa_aspace_t old_space = process_aspace(pid);
    vfs_process_cleanup(pid);
    process_exit(pid, (int)status);
    int next = process_next_runnable(pid);

    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        if (old_space) {
            aspace_destroy(old_space);
        }
        syscall_set_switch_frame(process_frame(next));
        return 0;
    }

    serial_puts("[oa] all processes exited\n");
    for (int p = 1; p < 8; p++) {
        int code = process_exit_code(p);
        if (code >= 0) {
            serial_puts("[pid ");
            serial_putu((unsigned long long)p);
            serial_puts("] code ");
            serial_putu((unsigned long long)code);
            serial_putc('\n');
        }
    }
    cpu_halt();
}

int posix_init(void) {
    vfs_init();
    syscall_register(SYS_WRITE, posix_write);
    syscall_register(SYS_OPEN, posix_open);
    syscall_register(SYS_READ, posix_read);
    syscall_register(SYS_CLOSE, posix_close);
    syscall_register(SYS_LSEEK, posix_lseek);
    syscall_register(SYS_UNLINK, posix_unlink);
    syscall_register(SYS_MKDIR, posix_mkdir);
    syscall_register(SYS_STAT, posix_stat);
    syscall_register(SYS_GETDENTS, posix_getdents);
    syscall_register(SYS_RMDIR, posix_rmdir);
    syscall_register(SYS_CHDIR, posix_chdir);
    syscall_register(SYS_GETCWD, posix_getcwd);
    syscall_register(SYS_WAIT, posix_wait);
    syscall_register(SYS_MMAP, posix_mmap);
    syscall_register(SYS_GETPID, posix_getpid);
    syscall_register(SYS_SPAWN, posix_spawn);
    syscall_register(SYS_EXECVE, posix_execve);
    syscall_register(SYS_EXIT, posix_exit);
    return 0;
}
