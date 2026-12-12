/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "userlib.h"

long oa_syscall(long nr, long arg) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = arg;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}

long oa_syscall3(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    register long x4 asm("x4") = a3;
    register long x5 asm("x5") = a4;
    register long x6 asm("x6") = a5;
    asm volatile("svc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x6)
                 : "memory");
    return x0;
}

unsigned long oa_strlen(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

int oa_str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

long oa_write(int fd, const void *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_WRITE, fd, (long)buf, (long)len);
}

long oa_read(int fd, void *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_READ, fd, (long)buf, (long)len);
}

long oa_pipe(int fds[2]) {
    return oa_syscall(OA_SYS_PIPE, (long)fds);
}

long oa_fork(void) {
    return oa_syscall(OA_SYS_FORK, 0);
}

long oa_mmap(unsigned long len) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, 0, 0, -1, 0);
}

long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, prot, 0, fd, (long)off);
}

long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot) {
    return oa_syscall6(OA_SYS_MMAP, 0, (long)len, prot, OA_MAP_SHARED,
                       fd, (long)off);
}

long oa_munmap(void *addr, unsigned long len) {
    return oa_syscall3(OA_SYS_MUNMAP, (long)addr, (long)len, 0);
}

long oa_kill(long pid, long sig) {
    return oa_syscall3(OA_SYS_KILL, pid, sig, 0);
}

long oa_dup(int fd) {
    return oa_syscall(OA_SYS_DUP, fd);
}

long oa_dup2(int oldfd, int newfd) {
    return oa_syscall3(OA_SYS_DUP2, oldfd, newfd, 0);
}

long oa_wait_nohang(long pid) {
    return oa_syscall(OA_SYS_WAIT_NOHANG, pid);
}

long oa_signal(int sig, oa_sighandler_t handler) {
    return oa_syscall3(OA_SYS_SIGACTION, sig, (long)handler, 0);
}

long oa_sigprocmask(int how, unsigned int mask) {
    return oa_syscall3(OA_SYS_SIGPROCMASK, how, (long)mask, 0);
}

long oa_mprotect(void *addr, unsigned long len, int prot) {
    return oa_syscall3(OA_SYS_MPROTECT, (long)addr, (long)len, prot);
}

long oa_msync(void *addr, unsigned long len) {
    return oa_syscall3(OA_SYS_MSYNC, (long)addr, (long)len, 0);
}

long oa_fstat(int fd, oa_stat_t *st) {
    return oa_syscall3(OA_SYS_FSTAT, fd, (long)st, 0);
}

long oa_getcpu(void) {
    return oa_syscall(OA_SYS_GETCPU, 0);
}

long oa_setaffinity(int pid, int cpu) {
    return oa_syscall3(OA_SYS_SETAFFINITY, pid, cpu, 0);
}

long oa_ps(char *buf, unsigned long len) {
    return oa_syscall3(OA_SYS_PS, (long)buf, (long)len, 0);
}

long oa_poweroff(void) {
    return oa_syscall(OA_SYS_POWEROFF, 0);
}

void oa_puts(const char *s) {
    oa_write(1, s, oa_strlen(s));
}

void oa_put_num(long value) {
    char buf[24];
    int i = 0;
    if (value < 0) {
        buf[i++] = '-';
        value = -value;
    }
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    oa_write(1, buf, (unsigned long)i);
}

long oa_read_line(char *buf, int max) {
    int len = 0;
    static int swallow_lf = 0;
    for (;;) {
        char c = 0;
        long n = oa_syscall3(OA_SYS_READ, 0, (long)&c, 1);
        if (n <= 0) {
            continue;
        }
        if (c == '\n' && swallow_lf) {
            swallow_lf = 0;
            continue;
        }
        swallow_lf = 0;
        if (c == '\r') {
            swallow_lf = 1;
        }
        if (c == '\r' || c == '\n') {
            oa_write(1, "\n", 1);
            buf[len] = 0;
            return len;
        }
        if (c == 8 || c == 127) {
            if (len > 0) {
                len--;
                oa_write(1, "\b \b", 3);
            }
            continue;
        }
        if (len < max - 1) {
            buf[len++] = c;
            oa_write(1, &c, 1);
        }
    }
}

int oa_split_line(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        if (argc >= max) {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
        }
    }
    if (argc < max) {
        argv[argc] = 0;
    }
    return argc;
}

void oa_make_path(char *out, unsigned long size, const char *name) {
    unsigned long i = 0;
    if (name[0] == '/') {
        while (name[i] && i + 1 < size) {
            out[i] = name[i];
            i++;
        }
        out[i] = 0;
        return;
    }
    const char *prefix = "/ext2/";
    unsigned long p = 0;
    while (prefix[p] && p + 1 < size) {
        out[p] = prefix[p];
        p++;
    }
    while (name[i] && p + 1 < size) {
        out[p++] = name[i++];
    }
    out[p] = 0;
}
