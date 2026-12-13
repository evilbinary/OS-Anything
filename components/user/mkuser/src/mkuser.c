/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"
#include "fs.h"
#include "fs_ipc.h"

#define MK_CHUNK (MK_MSG_WORDS - 1) * sizeof(unsigned long)

void *memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int c, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    while (n--) {
        *d++ = (unsigned char)c;
    }
    return dst;
}

long mk_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5) {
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

long mk_ipc_call(int ep, mk_msg_t *msg) {
    long result;
    do {
        result = mk_syscall6(MK_SYS_IPC_CALL, ep, (long)msg, 0, 0, 0, 0);
        if (result == MK_EAGAIN) {
            mk_yield();
        }
    } while (result == MK_EAGAIN);
    return result;
}

long mk_ipc_recv(int ep, mk_msg_t *msg) {
    return mk_syscall6(MK_SYS_IPC_RECV, ep, (long)msg, 0, 0, 0, 0);
}

long mk_ipc_try_recv(int ep, mk_msg_t *msg) {
    return mk_syscall6(MK_SYS_IPC_TRY_RECV, ep, (long)msg, 0, 0, 0, 0);
}

unsigned long mk_wait(unsigned long mask) {
    return (unsigned long)mk_syscall6(MK_SYS_WAIT, (long)mask, 0, 0, 0, 0, 0);
}

long mk_ipc_reply(mk_msg_t *msg) {
    return mk_syscall6(MK_SYS_IPC_REPLY, (long)msg, 0, 0, 0, 0, 0);
}

long mk_clock_get(void) {
    return mk_syscall6(MK_SYS_CLOCK_GET, 0, 0, 0, 0, 0, 0);
}

long mk_task_info(char *buf, unsigned long len) {
    return mk_syscall6(MK_SYS_TASK_INFO, (long)buf, (long)len, 0, 0, 0, 0);
}

long mk_spawn(const char *name) {
    return mk_syscall6(MK_SYS_SPAWN, (long)name, 0, 0, 0, 0, 0);
}

long mk_getcpu(void) {
    return mk_syscall6(MK_SYS_GETCPU, 0, 0, 0, 0, 0, 0);
}

void mk_yield(void) {
    mk_syscall6(MK_SYS_YIELD, 0, 0, 0, 0, 0, 0);
}

void mk_exit(int code) {
    mk_syscall6(MK_SYS_EXIT, code, 0, 0, 0, 0, 0);
    for (;;) {
    }
}

unsigned long mk_strlen(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

void mk_msg_set(mk_msg_t *msg, const char *text, unsigned long len) {
    if (len > MK_CHUNK) {
        len = MK_CHUNK;
    }
    msg->words[0] = len;
    memcpy(&msg->words[1], text, len);
}

long mk_console_write(const char *text, unsigned long len) {
    while (len > 0) {
        unsigned long chunk = len > MK_CHUNK ? MK_CHUNK : len;
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = MK_OP_CONSOLE_WRITE;
        mk_msg_set(&msg, text, chunk);
        long rc = mk_ipc_call(MK_EP_CONSOLE, &msg);
        if (rc < 0) {
            return rc;
        }
        text += chunk;
        len -= chunk;
    }
    return 0;
}

long mk_console_puts(const char *text) {
    return mk_console_write(text, mk_strlen(text));
}

long mk_console_readline(char *buf, unsigned long max) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_CONSOLE_READ;
    msg.words[0] = max;
    long rc = mk_ipc_call(MK_EP_CONSOLE, &msg);
    if (rc < 0) {
        return rc;
    }
    unsigned long len = msg.words[0];
    if (len > max) {
        len = max;
    }
    if (len > MK_CHUNK) {
        len = MK_CHUNK;
    }
    memcpy(buf, &msg.words[1], len);
    return (long)len;
}

void mk_print_u(unsigned long value) {
    char buf[24];
    int i = 0;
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
    mk_console_write(buf, (unsigned long)i);
}

long mk_clock_rpc(unsigned long op, unsigned long arg) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = op;
    msg.words[0] = arg;
    long rc = mk_ipc_call(MK_EP_CLOCK, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.words[0];
}

void mk_sleep(unsigned long ms) {
    unsigned long ticks = (ms * MK_TIMER_HZ + 999) / 1000;
    unsigned long long start = (unsigned long long)mk_clock_get();
    while ((unsigned long long)mk_clock_get() - start < ticks) {
        mk_yield();
    }
}

/* ------------------------------------------------------------------------- */
/* fs.v1 IPC binding: the public API stays local function-call; these stubs
 * marshal it to the fs service endpoint. */

static char g_fs_cwd[FS_IPC_MAX_PATH] = "/";

static unsigned long fs_str_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int fs_normalize(const char *path, char *out, unsigned long max) {
    if (!path || max < 2) {
        return -1;
    }
    char tmp[FS_IPC_MAX_PATH * 2];
    unsigned long tlen = 0;
    if (path[0] != '/') {
        while (g_fs_cwd[tlen] && tlen + 1 < sizeof(tmp)) {
            tmp[tlen] = g_fs_cwd[tlen];
            tlen++;
        }
    }
    if (tlen == 0 || tmp[tlen - 1] != '/') {
        if (tlen + 1 >= sizeof(tmp)) {
            return -1;
        }
        tmp[tlen++] = '/';
    }
    unsigned long plen = fs_str_len(path);
    if (tlen + plen >= sizeof(tmp)) {
        return -1;
    }
    memcpy(tmp + tlen, path, plen + 1);

    unsigned long olen = 1;
    out[0] = '/';
    out[1] = 0;
    const char *p = tmp;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        const char *start = p;
        while (*p && *p != '/') {
            p++;
        }
        unsigned long n = (unsigned long)(p - start);
        if (n == 1 && start[0] == '.') {
            continue;
        }
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            while (olen > 1 && out[olen - 1] != '/') {
                olen--;
            }
            if (olen > 1) {
                olen--;
            }
            out[olen] = 0;
            continue;
        }
        if (olen > 1) {
            if (olen + 1 >= max) {
                return -1;
            }
            out[olen++] = '/';
        }
        if (olen + n >= max) {
            return -1;
        }
        memcpy(out + olen, start, n);
        olen += n;
        out[olen] = 0;
    }
    return 0;
}

static int fs_msg_path_fits(const char *path, int first) {
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - first) * sizeof(unsigned long);
    return fs_str_len(path) + 1 <= cap;
}

static void fs_msg_put_path(mk_msg_t *msg, int first, const char *path) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (path[i] && i + 1 < cap) {
        dst[i] = (unsigned char)path[i];
        i++;
    }
    dst[i] = 0;
}

long fs_open(const char *path, int flags) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_OPEN;
    msg.words[0] = (unsigned long)flags;
    fs_msg_put_path(&msg, 1, abs);
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_read(int fd, void *buf, unsigned long len) {
    unsigned long total = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > FS_IPC_READ_CHUNK) {
            want = FS_IPC_READ_CHUNK;
        }
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = FS_IPC_OP_READ;
        msg.words[0] = (unsigned long)fd;
        msg.words[1] = want;
        long rc = mk_ipc_call(MK_EP_VFS, &msg);
        if (rc < 0) {
            return total ? (long)total : rc;
        }
        if (msg.code < 0) {
            return total ? (long)total : (long)msg.code;
        }
        unsigned long n = msg.words[0];
        if (n == 0) {
            break;
        }
        if (n > want) {
            n = want;
        }
        memcpy((unsigned char *)buf + total, &msg.words[1], n);
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_write(int fd, const void *buf, unsigned long len) {
    unsigned long total = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > FS_IPC_WRITE_CHUNK) {
            want = FS_IPC_WRITE_CHUNK;
        }
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = FS_IPC_OP_WRITE;
        msg.words[0] = (unsigned long)fd;
        msg.words[1] = want;
        memcpy(&msg.words[2], (const unsigned char *)buf + total, want);
        long rc = mk_ipc_call(MK_EP_VFS, &msg);
        if (rc < 0) {
            return total ? (long)total : rc;
        }
        if (msg.code < 0) {
            return total ? (long)total : (long)msg.code;
        }
        unsigned long n = msg.words[0];
        if (n == 0) {
            break;
        }
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_lseek(int fd, long offset, int whence) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_LSEEK;
    msg.words[0] = (unsigned long)fd;
    msg.words[1] = (unsigned long)offset;
    msg.words[2] = (unsigned long)whence;
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_close(int fd) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_CLOSE;
    msg.words[0] = (unsigned long)fd;
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_stat(const char *path, fs_stat_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_STAT;
    fs_msg_put_path(&msg, 0, abs);
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    out->size = msg.words[1];
    return 0;
}

long fs_readdir(const char *path, unsigned long cursor, fs_dirent_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_READDIR;
    msg.words[0] = cursor;
    fs_msg_put_path(&msg, 1, abs);
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    if (out->type == 0) {
        return 0;
    }
    unsigned long n = msg.words[1];
    if (n > FS_NAME_MAX) {
        n = FS_NAME_MAX;
    }
    memcpy(out->name, &msg.words[2], n);
    out->name[n] = 0;
    return 1;
}

long fs_mkdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_MKDIR;
    fs_msg_put_path(&msg, 0, abs);
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_unlink(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_UNLINK;
    fs_msg_put_path(&msg, 0, abs);
    long rc = mk_ipc_call(MK_EP_VFS, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_chdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    fs_stat_t st;
    long rc = fs_stat(abs, &st);
    if (rc < 0) {
        return rc;
    }
    if (st.type != FS_TYPE_DIR) {
        return FS_ENOTDIR;
    }
    unsigned long len = fs_str_len(abs);
    if (len + 1 > sizeof(g_fs_cwd)) {
        return FS_ERANGE;
    }
    memcpy(g_fs_cwd, abs, len + 1);
    return 0;
}

long fs_getcwd(char *buf, unsigned long len) {
    if (!buf) {
        return FS_EINVAL;
    }
    unsigned long n = fs_str_len(g_fs_cwd);
    if (n + 1 > len) {
        return FS_ERANGE;
    }
    memcpy(buf, g_fs_cwd, n + 1);
    return (long)n;
}
