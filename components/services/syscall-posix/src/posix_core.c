/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "posix.h"
#include "syscall.h"
#include "process.h"
#include "context.h"
#include "aspace.h"
#include "pmm.h"
#include "serial.h"
#include "cpu.h"
#include "timer.h"
#include "vfs.h"
#include "usercopy.h"
#include "sched.h"
#include "loader.h"
#include "smp.h"

void *memset(void *dst, int c, unsigned long n);
void *memcpy(void *dst, const void *src, unsigned long n);

#define SYS_WRITE 1
#define SYS_PID 2
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_CLOSE 5
#define SYS_TICKS 6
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
#define SYS_PIPE 42
#define SYS_FORK 43
#define SYS_MUNMAP 44
#define SYS_KILL 45
#define SYS_DUP 46
#define SYS_DUP2 47
#define SYS_WAIT_NOHANG 48
#define SYS_SIGACTION 49
#define SYS_SIGRETURN 50
#define SYS_SIGPROCMASK 51
#define SYS_MPROTECT 52
#define SYS_MSYNC 53
#define SYS_FSTAT 54
#define SYS_POWEROFF 55
#define SYS_PS 56
#define SYS_GETCPU 57
#define SYS_SETAFFINITY 58
#define SYS_EXIT 60

#define OA_POSIX_MMAP_BASE 0x48600000UL
#define OA_POSIX_MMAP_END 0x48800000UL
#define OA_USER_CODE_LO 0x48000000UL
#define OA_USER_CODE_HI 0x48200000UL
#define OA_USER_STACK_LO 0x48200000UL
#define OA_USER_STACK_HI 0x48400000UL
#define OA_USER_STACK_TOP OA_USER_STACK_HI
#define OA_SIGNAL_FRAME_MAX_WORDS 128UL
#define OA_SIGNAL_FRAME_BYTES context_frame_size()

#define OA_EXEC_BUF_SIZE (512UL * 1024UL)
#define OA_ARG_MAX 8
#define OA_ARG_LEN 96
#define OA_SCHED_PIDS 64

static unsigned char g_exec_buf[OA_EXEC_BUF_SIZE] __attribute__((aligned(16)));
static char g_arg_strings[OA_ARG_MAX][OA_ARG_LEN];
static char g_env_strings[OA_ARG_MAX][OA_ARG_LEN];
static oa_aspace_t g_idle_space;
static int g_exec_pending;

#define OA_PIPE_MAX 4
#define OA_PIPE_FD_BASE 20
#define OA_PIPE_SLOTS 8
#define OA_PIPE_BUF 512

typedef struct {
    int used;
    int readers;
    int writers;
    unsigned int head;
    unsigned int tail;
    unsigned int count;
    unsigned char buf[OA_PIPE_BUF];
} oa_pipe_t;

typedef struct {
    int used;
    int pipe;
    int write_end;
} oa_pipe_fd_t;

#define OA_MAP_SHARED 1
#define OA_MMAP_META_MAX 4
#define OA_POSIX_PID_BUCKETS 64

typedef struct {
    int used;
    unsigned long va;
    unsigned long size;
    unsigned long off;
    unsigned long fsize;
    int fd;
    int writable;
    int demand;
} oa_mmap_meta_t;

typedef struct {
    int used;
    int op;
    int pipe;
    int fd;
    long user_buf;
    unsigned long len;
    unsigned char data[128];
} oa_pipe_wait_t;

typedef struct oa_posix_proc {
    int pid;
    oa_pipe_fd_t pipe_fds[OA_PIPE_SLOTS];
    unsigned long sig_handlers[32];
    unsigned int sig_pending;
    unsigned int sig_blocked;
    oa_mmap_meta_t mmap_meta[OA_MMAP_META_MAX];
    int redirect[3];
    oa_pipe_wait_t pipe_wait;
    struct oa_posix_proc *next;
} oa_posix_proc_t;

static oa_pipe_t g_pipes[OA_PIPE_MAX];
static oa_posix_proc_t *g_procs[OA_POSIX_PID_BUCKETS];
static unsigned long long g_user_tick;
static int g_user_tick_pid;

static oa_posix_proc_t *posix_proc(int pid, int create) {
    if (pid <= 0) {
        return 0;
    }
    unsigned int bucket = (unsigned int)pid % OA_POSIX_PID_BUCKETS;
    for (oa_posix_proc_t *p = g_procs[bucket]; p; p = p->next) {
        if (p->pid == pid) {
            return p;
        }
    }
    if (!create) {
        return 0;
    }
    oa_posix_proc_t *p = pmm_alloc();
    if (!p) {
        return 0;
    }
    memset(p, 0, 4096);
    p->pid = pid;
    for (int fd = 0; fd < 3; fd++) {
        p->redirect[fd] = -1;
    }
    p->next = g_procs[bucket];
    g_procs[bucket] = p;
    return p;
}

#define POSIX_PROC(pid) (posix_proc((pid), 1))
#define P_PIPE_FDS(pid) (POSIX_PROC(pid)->pipe_fds)
#define P_SIG_HANDLERS(pid) (POSIX_PROC(pid)->sig_handlers)
#define P_SIG_PENDING(pid) (POSIX_PROC(pid)->sig_pending)
#define P_SIG_BLOCKED(pid) (POSIX_PROC(pid)->sig_blocked)
#define P_MMAP_META(pid) (POSIX_PROC(pid)->mmap_meta)
#define P_REDIRECT(pid) (POSIX_PROC(pid)->redirect)
#define P_PIPE_WAIT(pid) (POSIX_PROC(pid)->pipe_wait)

static void pipe_service_readers(int pipe_index);
static void pipe_service_writers(int pipe_index);
static void pipe_close_fd(int pid, int fd);
static void terminate_current(int status, const char *reason);
static long pipe_block_current(void);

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

static int valid_pipe_pid(int pid) {
    return pid > 0 && posix_proc(pid, 1) != 0;
}

static int pipe_fd_slot(int fd) {
    int slot = fd - OA_PIPE_FD_BASE;
    return (slot >= 0 && slot < OA_PIPE_SLOTS) ? slot : -1;
}

static int pipe_alloc_fd(int pid, int pipe, int write_end) {
    if (!valid_pipe_pid(pid) || pipe < 0 || pipe >= OA_PIPE_MAX) {
        return -22;
    }
    for (int slot = 0; slot < OA_PIPE_SLOTS; slot++) {
        if (!P_PIPE_FDS(pid)[slot].used) {
            P_PIPE_FDS(pid)[slot].used = 1;
            P_PIPE_FDS(pid)[slot].pipe = pipe;
            P_PIPE_FDS(pid)[slot].write_end = write_end;
            return OA_PIPE_FD_BASE + slot;
        }
    }
    return -24;
}

static int pipe_dup_fd(int dst_pid, int src_pid, int src) {
    int slot = pipe_fd_slot(src);
    if (!valid_pipe_pid(dst_pid) || !valid_pipe_pid(src_pid) ||
        slot < 0 || !P_PIPE_FDS(src_pid)[slot].used) {
        return -22;
    }
    oa_pipe_fd_t *fd = &P_PIPE_FDS(src_pid)[slot];
    int out = pipe_alloc_fd(dst_pid, fd->pipe, fd->write_end);
    if (out < 0) {
        return out;
    }
    if (fd->write_end) {
        g_pipes[fd->pipe].writers++;
    } else {
        g_pipes[fd->pipe].readers++;
    }
    return out;
}

static int pipe_dup2_fd(int pid, int src, int dst) {
    int sslot = pipe_fd_slot(src);
    int dslot = pipe_fd_slot(dst);
    if (!valid_pipe_pid(pid) || sslot < 0 || dslot < 0 ||
        !P_PIPE_FDS(pid)[sslot].used) {
        return -9;
    }
    if (sslot == dslot) {
        return dst;
    }
    oa_pipe_fd_t saved = P_PIPE_FDS(pid)[sslot];
    if (P_PIPE_FDS(pid)[dslot].used) {
        pipe_close_fd(pid, dst);
    }
    P_PIPE_FDS(pid)[dslot] = saved;
    if (saved.write_end) {
        g_pipes[saved.pipe].writers++;
    } else {
        g_pipes[saved.pipe].readers++;
    }
    return dst;
}

static long pipe_block_current(void) {
    int current = process_current();
    if (process_block(current, 0) != 0) {
        return -22;
    }
    int next = posix_pick_next(current);
    if (next > 0) {
        void *next_frame = process_switch_to(next);
        posix_deliver_signal((unsigned long *)next_frame);
        syscall_set_switch_frame(next_frame);
        return 0;
    }
    posix_idle_release(0);
    return 0;
}

static void pipe_service_readers(int pipe_index) {
    oa_pipe_t *pipe = &g_pipes[pipe_index];
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
        if (!wait->used || wait->op != 0 || wait->pipe != pipe_index) {
            continue;
        }
        unsigned long n = 0;
        if (pipe->count > 0) {
            n = wait->len;
            if (n > pipe->count) {
                n = pipe->count;
            }
        } else if (pipe->writers > 0) {
            continue;
        }
        unsigned char temp[128];
        for (unsigned long i = 0; i < n; i++) {
            temp[i] = pipe->buf[pipe->head];
            pipe->head = (pipe->head + 1) % OA_PIPE_BUF;
            pipe->count--;
        }
        long result = (long)n;
        if (n > 0) {
            oa_aspace_t prev = aspace_current();
            oa_aspace_t space = process_aspace(pid);
            if (!space || aspace_switch(space) != 0 ||
                copy_to_user((void *)wait->user_buf, temp, n) != 0) {
                result = -14;
            }
            if (space) {
                aspace_switch(prev);
            }
        }
        process_set_result(pid, (unsigned long)result);
        wait->used = 0;
        process_wake(pid);
    }
}

static void pipe_service_writers(int pipe_index) {
    oa_pipe_t *pipe = &g_pipes[pipe_index];
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
        if (!wait->used || wait->op != 1 || wait->pipe != pipe_index) {
            continue;
        }
        long result = 0;
        if (pipe->readers == 0) {
            result = -32;
        } else {
            unsigned long space = OA_PIPE_BUF - pipe->count;
            if (space < wait->len) {
                continue;
            }
            for (unsigned long i = 0; i < wait->len; i++) {
                pipe->buf[pipe->tail] = wait->data[i];
                pipe->tail = (pipe->tail + 1) % OA_PIPE_BUF;
                pipe->count++;
            }
            result = (long)wait->len;
        }
        process_set_result(pid, (unsigned long)result);
        wait->used = 0;
        process_wake(pid);
    }
}

static void pipe_close_fd(int pid, int fd) {
    int slot = pipe_fd_slot(fd);
    if (!valid_pipe_pid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used) {
        return;
    }
    oa_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    oa_pipe_t *pipe = &g_pipes[entry->pipe];
    int pipe_index = entry->pipe;
    if (entry->write_end) {
        if (pipe->writers > 0) {
            pipe->writers--;
        }
    } else if (pipe->readers > 0) {
        pipe->readers--;
    }
    entry->used = 0;
    if (pipe->writers == 0) {
        pipe_service_readers(pipe_index);
    }
    if (pipe->readers == 0) {
        pipe_service_writers(pipe_index);
    }
    if (pipe->readers == 0 && pipe->writers == 0) {
        pipe->used = 0;
    }
}

static long pipe_read_fd(int pid, int fd, void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!valid_pipe_pid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        !buf || len == 0) {
        return -22;
    }
    oa_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    if (entry->write_end) {
        return -9;
    }
    oa_pipe_t *pipe = &g_pipes[entry->pipe];
    if (pipe->count == 0) {
        return pipe->writers > 0 ? -11 : 0;
    }
    unsigned long n = len;
    if (n > pipe->count) {
        n = pipe->count;
    }
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        out[i] = pipe->buf[pipe->head];
        pipe->head = (pipe->head + 1) % OA_PIPE_BUF;
        pipe->count--;
    }
    pipe_service_writers(entry->pipe);
    return (long)n;
}

static long pipe_write_fd(int pid, int fd, const void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!valid_pipe_pid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        !buf || len == 0) {
        return -22;
    }
    oa_pipe_fd_t *entry = &P_PIPE_FDS(pid)[slot];
    if (!entry->write_end) {
        return -9;
    }
    oa_pipe_t *pipe = &g_pipes[entry->pipe];
    if (pipe->readers == 0) {
        return -32;
    }
    unsigned long space = OA_PIPE_BUF - pipe->count;
    if (space == 0) {
        return -11;
    }
    unsigned long n = len;
    if (n > space) {
        n = space;
    }
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < n; i++) {
        pipe->buf[pipe->tail] = in[i];
        pipe->tail = (pipe->tail + 1) % OA_PIPE_BUF;
        pipe->count++;
    }
    pipe_service_readers(entry->pipe);
    return (long)n;
}

static long pipe_block_read(int pid, int fd, void *user_buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!valid_pipe_pid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        P_PIPE_WAIT(pid).used) {
        return -22;
    }
    oa_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
    wait->used = 1;
    wait->op = 0;
    wait->pipe = P_PIPE_FDS(pid)[slot].pipe;
    wait->fd = fd;
    wait->user_buf = (long)user_buf;
    wait->len = len;
    long rc = pipe_block_current();
    if (rc < 0) {
        wait->used = 0;
    }
    return rc;
}

static long pipe_block_write(int pid, int fd, const void *buf, unsigned long len) {
    int slot = pipe_fd_slot(fd);
    if (!valid_pipe_pid(pid) || slot < 0 || !P_PIPE_FDS(pid)[slot].used ||
        P_PIPE_WAIT(pid).used || len > sizeof(P_PIPE_WAIT(pid).data)) {
        return -22;
    }
    oa_pipe_wait_t *wait = &P_PIPE_WAIT(pid);
    wait->used = 1;
    wait->op = 1;
    wait->pipe = P_PIPE_FDS(pid)[slot].pipe;
    wait->fd = fd;
    wait->len = len;
    const unsigned char *in = (const unsigned char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        wait->data[i] = in[i];
    }
    long rc = pipe_block_current();
    if (rc < 0) {
        wait->used = 0;
    }
    return rc;
}

static void pipe_process_cleanup(int pid) {
    if (!valid_pipe_pid(pid)) {
        return;
    }
    P_PIPE_WAIT(pid).used = 0;
    for (int slot = 0; slot < OA_PIPE_SLOTS; slot++) {
        if (P_PIPE_FDS(pid)[slot].used) {
            pipe_close_fd(pid, OA_PIPE_FD_BASE + slot);
        }
    }
    for (int fd = 0; fd < 3; fd++) {
        P_REDIRECT(pid)[fd] = -1;
    }
}

static void pipe_cancel_wait(int pid) {
    if (valid_pipe_pid(pid)) {
        P_PIPE_WAIT(pid).used = 0;
    }
}

static void mmap_meta_clear(int pid) {
    if (!valid_pipe_pid(pid)) {
        return;
    }
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        if (P_MMAP_META(pid)[i].used) {
            if (P_MMAP_META(pid)[i].fd >= 0) {
                vfs_close(pid, P_MMAP_META(pid)[i].fd);
            }
            P_MMAP_META(pid)[i].used = 0;
        }
    }
}

void posix_process_cleanup(int pid) {
    pipe_process_cleanup(pid);
    vfs_process_cleanup(pid);
    mmap_meta_clear(pid);
    if (valid_pipe_pid(pid)) {
        P_SIG_PENDING(pid) = 0;
        P_SIG_BLOCKED(pid) = 0;
        for (int sig = 0; sig < 32; sig++) {
            P_SIG_HANDLERS(pid)[sig] = 0;
        }
    }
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
    int pid = process_current();
    char kbuf[128];
    unsigned long n = (unsigned long)len;
    if (n > sizeof(kbuf)) {
        n = sizeof(kbuf);
    }
    if (n == 0) {
        return 0;
    }
    if (valid_pipe_pid(pid) && fd == 0 && P_REDIRECT(pid)[0] >= 0) {
        fd = P_REDIRECT(pid)[0];
    }
    if (pipe_fd_slot((int)fd) >= 0) {
        long read = pipe_read_fd(pid, (int)fd, kbuf, n);
        if (read == -11) {
            return pipe_block_read(pid, (int)fd, (void *)buf, n);
        }
        if (read > 0 && copy_to_user((void *)buf, kbuf, (unsigned long)read) != 0) {
            return -14;
        }
        return read;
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
    long read = vfs_read(pid, (int)fd, kbuf, n);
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
    if (pipe_fd_slot((int)fd) >= 0) {
        pipe_close_fd(process_current(), (int)fd);
        return 0;
    }
    return vfs_close(process_current(), (int)fd);
}

static long posix_lseek(long fd, long offset, long whence, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (pipe_fd_slot((int)fd) >= 0) {
        return -29;
    }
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
    if (pipe_fd_slot((int)fd) >= 0) {
        return -22;
    }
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
    int pid = process_current();
    if ((fd == 1 || fd == 2) && valid_pipe_pid(pid) && P_REDIRECT(pid)[fd] >= 0) {
        fd = P_REDIRECT(pid)[fd];
    }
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
    if (pipe_fd_slot((int)fd) >= 0) {
        long written = pipe_write_fd(pid, (int)fd, kbuf, n);
        if (written == -32) {
            if (valid_pipe_pid(pid)) {
                unsigned long handler = P_SIG_HANDLERS(pid)[13];
                if (handler > 1) {
                    P_SIG_PENDING(pid) |= 1U << 12;
                    return -32;
                }
                if (handler == 1) {
                    return -32;
                }
            }
            terminate_current(-13, "sigpipe");
            return -32;
        }
        if (written == -11) {
            return pipe_block_write(pid, (int)fd, kbuf, n);
        }
        return written;
    }
    if (fd == 1 || fd == 2) {
        for (unsigned long i = 0; i < n; i++) {
            serial_putc(kbuf[i]);
        }
        return (long)n;
    }
    return vfs_write(pid, (int)fd, kbuf, n);
}

static unsigned long posix_mmap_fill(oa_aspace_t space, unsigned long va) {
    (void)space;
    int pid = process_current();
    if (!valid_pipe_pid(pid)) {
        return 0;
    }
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        oa_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used || !meta->demand) {
            continue;
        }
        if (va >= meta->va && va < meta->va + meta->size) {
            unsigned long file_off = meta->off + (va - meta->va);
            return vfs_cache_get(pid, meta->fd, file_off);
        }
    }
    return 0;
}

static long posix_mmap(long addr, long len, long prot, long flags, long fd, long off) {
    (void)addr;
    if (len <= 0) {
        len = 4096;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE - 4095UL) {
        return -22;
    }
    unsigned long pages = (size + 4095UL) / 4096UL;
    if (fd < 0) {
        unsigned long va = aspace_mmap_alloc(aspace_current(), pages);
        return va ? (long)va : -1;
    }
    int shared = (flags & OA_MAP_SHARED) != 0;
    if (off < 0 || (off & 0xFFFUL) ||
        (prot != OA_PROT_READ &&
         prot != (OA_PROT_READ | OA_PROT_WRITE))) {
        return -22;
    }
    int pid = process_current();
    if (!valid_pipe_pid(pid) || pipe_fd_slot((int)fd) >= 0 ||
        !vfs_fd_valid(pid, (int)fd)) {
        return -22;
    }
    int meta_index = -1;
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        if (!P_MMAP_META(pid)[i].used) {
            meta_index = i;
            break;
        }
    }
    if (meta_index < 0) {
        return -1;
    }
    int dupfd = vfs_dup(pid, pid, (int)fd);
    if (dupfd < 0) {
        return -1;
    }
    unsigned long va = aspace_mmap_alloc(aspace_current(), pages);
    if (!va) {
        vfs_close(pid, dupfd);
        return -1;
    }
    long saved = vfs_seek(pid, (int)fd, 0, OA_VFS_SEEK_CUR);
    long fsize = vfs_seek(pid, (int)fd, 0, OA_VFS_SEEK_END);
    if (fsize < 0) {
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
        aspace_unmap(aspace_current(), va, size);
        vfs_close(pid, dupfd);
        return -1;
    }
    int demand = (prot & OA_PROT_WRITE) == 0;
    if (demand) {
        if (aspace_protect(aspace_current(), va, size, (unsigned long)prot) != 0) {
            vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
            aspace_unmap(aspace_current(), va, size);
            vfs_close(pid, dupfd);
            return -1;
        }
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
    } else {
        unsigned long done = 0;
        while (done < size) {
            void *page = pmm_alloc();
            if (!page) {
                break;
            }
            memset(page, 0, 4096);
            unsigned long file_off = (unsigned long)off + done;
            if (file_off < (unsigned long)fsize) {
                vfs_seek(pid, (int)fd, (long)file_off, OA_VFS_SEEK_SET);
                unsigned long want = 4096;
                if (want > (unsigned long)fsize - file_off) {
                    want = (unsigned long)fsize - file_off;
                }
                if (vfs_read(pid, (int)fd, page, want) < 0) {
                    pmm_free(page);
                    break;
                }
            }
            if (aspace_map(aspace_current(), va + done, (unsigned long)page,
                           4096, 0) != 0) {
                pmm_free(page);
                break;
            }
            done += 4096;
        }
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
        if (done != size) {
            if (done > 0) {
                aspace_unmap(aspace_current(), va, done);
            }
            vfs_close(pid, dupfd);
            return -1;
        }
        if (aspace_protect(aspace_current(), va, size, (unsigned long)prot) != 0) {
            aspace_unmap(aspace_current(), va, size);
            vfs_close(pid, dupfd);
            return -1;
        }
        if ((prot & OA_PROT_WRITE) && !shared) {
            aspace_mmap_private(aspace_current(), va, size);
        }
    }
    oa_mmap_meta_t *meta = &P_MMAP_META(pid)[meta_index];
    meta->used = 1;
    meta->va = va;
    meta->size = size;
    meta->off = (unsigned long)off;
    meta->fsize = (unsigned long)fsize;
    meta->fd = dupfd;
    meta->writable = shared && ((prot & OA_PROT_WRITE) != 0);
    meta->demand = demand;
    return (long)va;
}

static long posix_dup(long oldfd, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid)) {
        return -9;
    }
    int fd = (int)oldfd;
    if (pipe_fd_slot(fd) >= 0) {
        return pipe_dup_fd(pid, pid, fd);
    }
    if (vfs_fd_valid(pid, fd)) {
        return vfs_dup(pid, pid, fd);
    }
    return -9;
}

static long posix_dup2(long oldfd, long newfd, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid)) {
        return -9;
    }
    int src = (int)oldfd;
    int dst = (int)newfd;
    int sslot = pipe_fd_slot(src);
    if (sslot >= 0) {
        if (!P_PIPE_FDS(pid)[sslot].used) {
            return -9;
        }
    } else if (!vfs_fd_valid(pid, src)) {
        return -9;
    }
    if (src == dst) {
        return dst;
    }
    if (dst >= 0 && dst <= 2) {
        P_REDIRECT(pid)[dst] = src;
        return dst;
    }
    if (sslot >= 0) {
        if (pipe_fd_slot(dst) < 0) {
            return -9;
        }
        return pipe_dup2_fd(pid, src, dst);
    }
    if (dst < OA_VFS_FD_FIRST || dst >= OA_VFS_MAX_FDS) {
        return -9;
    }
    return vfs_dup2(pid, src, dst);
}

static long posix_mprotect(long addr, long len, long prot, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE) {
        return -22;
    }
    size = (size + 4095UL) & ~4095UL;
    return aspace_protect(aspace_current(), (unsigned long)addr, size,
                          (unsigned long)prot);
}

static void mmap_meta_writeback_range(int pid, oa_mmap_meta_t *meta,
                                      unsigned long va, unsigned long size) {
    if (!meta->writable) {
        return;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long file_off = meta->off + (va - meta->va) + offset;
        if (file_off >= meta->fsize) {
            break;
        }
        unsigned long want = 4096;
        if (want > meta->fsize - file_off) {
            want = meta->fsize - file_off;
        }
        vfs_seek(pid, meta->fd, (long)file_off, OA_VFS_SEEK_SET);
        vfs_write(pid, meta->fd, (void *)(va + offset), want);
    }
}

static void mmap_meta_writeback(int pid, unsigned long va, unsigned long size) {
    if (!valid_pipe_pid(pid)) {
        return;
    }
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        oa_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used || meta->va != va || meta->size != size) {
            continue;
        }
        mmap_meta_writeback_range(pid, meta, meta->va, meta->size);
        if (meta->fd >= 0) {
            vfs_close(pid, meta->fd);
        }
        meta->used = 0;
    }
}

static long posix_msync(long addr, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = ((unsigned long)len + 4095UL) & ~4095UL;
    unsigned long va = (unsigned long)addr;
    if ((va & 0xFFFUL) || va < OA_POSIX_MMAP_BASE ||
        va + size > OA_POSIX_MMAP_END) {
        return -22;
    }
    int pid = process_current();
    if (!valid_pipe_pid(pid)) {
        return -22;
    }
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        oa_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used) {
            continue;
        }
        if (va >= meta->va && va + size <= meta->va + meta->size) {
            mmap_meta_writeback_range(pid, meta, va, size);
            return 0;
        }
    }
    return -22;
}

static long posix_munmap(long addr, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE) {
        return -22;
    }
    size = (size + 4095UL) & ~4095UL;
    unsigned long va = (unsigned long)addr;
    if ((va & 0xFFFUL) || va < OA_POSIX_MMAP_BASE ||
        va + size > OA_POSIX_MMAP_END) {
        return -22;
    }
    mmap_meta_writeback(process_current(), va, size);
    return aspace_unmap(aspace_current(), va, size);
}

static long posix_fstat(long fd, long buf, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (buf <= 0) {
        return -22;
    }
    oa_vfs_stat_t st;
    int rc = vfs_fstat(process_current(), (int)fd, &st);
    if (rc < 0) {
        return rc;
    }
    oa_vfs_stat_t out;
    out.type = st.type;
    out.size = st.size;
    if (copy_to_user((void *)buf, &out, sizeof(out)) != 0) {
        return -14;
    }
    return 0;
}

static long posix_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)cpu_id();
}

static long posix_setaffinity(long pid, long cpu, long a2, long a3, long a4,
                              long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (pid == 0) {
        pid = (long)process_current();
    }
    return (long)process_set_affinity((oa_pid_t)pid, (int)cpu);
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

void posix_set_idle_space(oa_aspace_t space) {
    g_idle_space = space;
}

int posix_take_exec_pending(void) {
    int pending = g_exec_pending;
    g_exec_pending = 0;
    return pending;
}

int posix_pick_next(int current) {
    (void)current;
    int pids[OA_SCHED_PIDS];
    int count = 0;
    for (oa_pid_t pid = process_first();
         pid > 0 && count < OA_SCHED_PIDS;
         pid = process_next(pid)) {
        if (process_is_available(pid)) {
            pids[count++] = (int)pid;
        }
    }
    int next = sched_pick_pid((int)cpu_id(), pids, count);
    return next > 0 ? next : 0;
}

void posix_idle_release(oa_aspace_t old_space) {
    process_set_current(0);
    if (g_idle_space && aspace_current() != g_idle_space) {
        aspace_switch(g_idle_space);
    }
    if (old_space) {
        aspace_destroy(old_space);
    }
    process_reap_orphans();
    smp_unlock_all();
    cpu_irq_enable();
    for (;;) {
        cpu_wfi();
    }
}

static long posix_pid(long ptr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    unsigned long long tick = timer_ticks();
    if (pid > 0 && (pid != g_user_tick_pid || g_user_tick != tick)) {
        g_user_tick_pid = pid;
        g_user_tick = tick;
        unsigned long magic = *(volatile unsigned long *)0x48400000UL;
        unsigned long mapped = 0;
        if (ptr) {
            copy_from_user(&mapped, (const void *)ptr, sizeof(mapped));
        }
        serial_puts("[pid ");
        serial_putu((unsigned long long)pid);
        serial_puts(" magic ");
        serial_putu(magic);
        serial_puts(" mmap ");
        serial_putu(mapped);
        serial_puts("] EL0\n");
    }
    return pid;
}

static long posix_ticks(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)timer_ticks();
}

static int ps_append(char *buf, int pos, int max, const char *text) {
    while (*text && pos < max) {
        buf[pos++] = *text++;
    }
    return pos;
}

static int ps_number(char *buf, int pos, int max, long value) {
    char tmp[24];
    int n = 0;
    if (value < 0) {
        if (pos < max) {
            buf[pos++] = '-';
        }
        value = -value;
    }
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos < max) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

static const char *ps_state(int state) {
    switch (state) {
        case 1:
            return "runnable";
        case 2:
            return "blocked";
        case 3:
            return "dead";
        case 4:
            return "stopped";
        default:
            return "unknown";
    }
}

static long posix_ps(long buf, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return -22;
    }
    char kbuf[512];
    int max = (int)sizeof(kbuf);
    int pos = ps_append(kbuf, 0, max, "PID PPID STATE    EXIT\n");
    int current = process_current();
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_process_info_t info;
        if (process_info(pid, &info) != 0) {
            continue;
        }
        pos = ps_number(kbuf, pos, max, info.pid);
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_number(kbuf, pos, max, info.parent);
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_append(kbuf, pos, max, ps_state(info.state));
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_number(kbuf, pos, max, info.exit_code);
        if (pid == current) {
            pos = ps_append(kbuf, pos, max, " *");
        }
        pos = ps_append(kbuf, pos, max, "\n");
    }
    if ((long)pos > len) {
        pos = (int)len;
    }
    if (copy_to_user((void *)buf, kbuf, (unsigned long)pos) != 0) {
        return -14;
    }
    return pos;
}

static long posix_poweroff(long a0, long a1, long a2, long a3, long a4,
                           long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    serial_puts("[oa] poweroff\n");
    register unsigned long x0 asm("x0") = 0x84000008UL;
    asm volatile("hvc #0" : "+r"(x0) : : "memory");
    cpu_halt();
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
        int next = posix_pick_next(current);
        if (next > 0) {
            void *next_frame = process_switch_to(next);
            posix_deliver_signal((unsigned long *)next_frame);
            syscall_set_switch_frame(next_frame);
            return 0;
        }
        posix_idle_release(0);
        return 0;
    }
    return child;
}

static long posix_wait_nohang(long pid, long a1, long a2, long a3, long a4, long a5) {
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
    return child;
}

static int spawn_dup_fd(int child, int parent, int fd) {
    if (pipe_fd_slot(fd) >= 0) {
        return pipe_dup_fd(child, parent, fd);
    }
    if (fd >= 3) {
        return vfs_dup(parent, child, fd);
    }
    return -22;
}

static long posix_sigaction(long sig, long handler, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid) || sig < 1 || sig >= 32) {
        return -22;
    }
    if (sig == 9 || sig == 19) {
        return -22;
    }
    if (handler != 0 && handler != 1 &&
        (handler < (long)OA_USER_CODE_LO || handler >= (long)OA_USER_CODE_HI)) {
        return -22;
    }
    P_SIG_HANDLERS(pid)[sig] = (unsigned long)handler;
    return 0;
}

static long posix_sigreturn(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid)) {
        return -22;
    }
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (!frame) {
        return -22;
    }
    unsigned long frame_bytes = OA_SIGNAL_FRAME_BYTES;
    if (frame_bytes == 0 ||
        frame_bytes / sizeof(unsigned long) > OA_SIGNAL_FRAME_MAX_WORDS) {
        return -22;
    }
    unsigned long saved = 0;
    context_frame_get(frame, OA_CONTEXT_REG_SP, &saved);
    if ((saved & 0xFUL) || saved < OA_USER_STACK_LO + frame_bytes ||
        saved > OA_USER_STACK_HI) {
        terminate_current(-1, "bad sigreturn");
        return 0;
    }
    unsigned long buf[OA_SIGNAL_FRAME_MAX_WORDS];
    if (copy_from_user(buf, (const void *)saved, frame_bytes) != 0) {
        terminate_current(-1, "bad sigreturn");
        return 0;
    }
    unsigned long spsr = 0, elr = 0, sp = 0, retval = 0;
    context_frame_get(buf, OA_CONTEXT_REG_PSR, &spsr);
    context_frame_get(buf, OA_CONTEXT_REG_PC, &elr);
    context_frame_get(buf, OA_CONTEXT_REG_SP, &sp);
    context_frame_get(buf, OA_CONTEXT_REG_RETURN, &retval);
    if ((spsr & 0xFUL) != 0 || elr < OA_USER_CODE_LO || elr >= OA_USER_CODE_HI ||
        sp < OA_USER_STACK_LO || sp >= OA_USER_STACK_HI) {
        terminate_current(-1, "bad sigreturn");
        return 0;
    }
    memcpy(frame, buf, frame_bytes);
    return (long)retval;
}

static long posix_sigprocmask(long how, long mask, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid) || how < 0 || how > 2) {
        return -22;
    }
    unsigned int old = P_SIG_BLOCKED(pid);
    unsigned int value = (unsigned int)mask;
    if (how == 0) {
        P_SIG_BLOCKED(pid) |= value;
    } else if (how == 1) {
        P_SIG_BLOCKED(pid) &= ~value;
    } else {
        P_SIG_BLOCKED(pid) = value;
    }
    P_SIG_BLOCKED(pid) &= ~((1U << (9 - 1)) | (1U << (19 - 1)));
    return (long)old;
}

void posix_deliver_signal(unsigned long *frame) {
    int pid = process_current();
    if (!valid_pipe_pid(pid) || !frame) {
        return;
    }
    unsigned long frame_bytes = OA_SIGNAL_FRAME_BYTES;
    if (frame_bytes == 0 ||
        frame_bytes / sizeof(unsigned long) > OA_SIGNAL_FRAME_MAX_WORDS) {
        return;
    }
    unsigned long psr = 0;
    if (context_frame_get(frame, OA_CONTEXT_REG_PSR, &psr) != OA_CONTEXT_OK ||
        (psr & 0xFUL) != 0) {
        return;
    }
    for (int sig = 1; sig < 32; sig++) {
        unsigned int bit = 1U << (sig - 1);
        if (!(P_SIG_PENDING(pid) & bit) || (P_SIG_BLOCKED(pid) & bit)) {
            continue;
        }
        unsigned long handler = P_SIG_HANDLERS(pid)[sig];
        P_SIG_PENDING(pid) &= ~bit;
        if (handler <= 1 || handler < OA_USER_CODE_LO || handler >= OA_USER_CODE_HI) {
            continue;
        }
        unsigned long sp = 0;
        context_frame_get(frame, OA_CONTEXT_REG_SP, &sp);
        if (sp < OA_USER_STACK_LO + frame_bytes ||
            sp > OA_USER_STACK_HI) {
            continue;
        }
        unsigned long saved = (sp - frame_bytes) & ~0xFUL;
        if (saved < OA_USER_STACK_LO ||
            saved + frame_bytes > OA_USER_STACK_HI) {
            continue;
        }
        if (copy_to_user((void *)saved, frame, frame_bytes) != 0) {
            continue;
        }
        context_frame_set(frame, OA_CONTEXT_REG_RETURN, (unsigned long)sig);
        context_frame_set(frame, OA_CONTEXT_REG_LR, OA_SIGNAL_TRAMPOLINE_VA);
        context_frame_set(frame, OA_CONTEXT_REG_PC, handler);
        context_frame_set(frame, OA_CONTEXT_REG_SP, saved);
        return;
    }
}

static long posix_kill(long pid, long sig, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    oa_process_info_t info;
    if (pid <= 0 || sig <= 0 || sig > 31 ||
        process_info((oa_pid_t)pid, &info) != 0) {
        return -22;
    }
    int current = (int)pid == process_current();
    int runnable = process_is_runnable((oa_pid_t)pid);
    int blocked = process_is_blocked((oa_pid_t)pid);
    int stopped = process_is_stopped((oa_pid_t)pid);
    if (sig == 19) {
        if (current) {
            return -22;
        }
        if (runnable) {
            return process_stop((oa_pid_t)pid);
        }
        return stopped ? 0 : -22;
    }
    if (sig == 18) {
        if (current) {
            return 0;
        }
        if (stopped) {
            return process_continue((oa_pid_t)pid);
        }
        return (runnable || blocked) ? 0 : -22;
    }
    if (!current && !runnable && !blocked && !stopped) {
        return -22;
    }
    unsigned int bit = 1U << (sig - 1);
    unsigned long handler = P_SIG_HANDLERS((int)pid)[(int)sig];
    if (sig != 9 && handler > 1) {
        P_SIG_PENDING((int)pid) |= bit;
        if (current) {
            return 0;
        }
        if (blocked && !(P_SIG_BLOCKED((int)pid) & bit)) {
            pipe_cancel_wait((int)pid);
            process_set_result((oa_pid_t)pid, (unsigned long)-4);
            process_wake((oa_pid_t)pid);
        }
        return 0;
    }
    if (sig != 9 && handler == 1) {
        return 0;
    }
    if (current) {
        terminate_current((int)-sig, "self-kill");
        return 0;
    }
    oa_aspace_t space = process_aspace((oa_pid_t)pid);
    if (!space) {
        return -22;
    }
    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] killed\n");
    posix_process_cleanup((oa_pid_t)pid);
    process_exit((oa_pid_t)pid, (int)-sig);
    aspace_destroy(space);
    process_reap_orphans();
    return 0;
}

static unsigned long arg_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int copy_user_string(char *dst, unsigned long size, const char *src) {
    if (!dst || size == 0 || !src) {
        return -22;
    }
    for (unsigned long i = 0; i + 1 < size; i++) {
        char c = 0;
        if (copy_from_user(&c, src + i, 1) != 0) {
            return -14;
        }
        dst[i] = c;
        if (c == 0) {
            return 0;
        }
    }
    dst[size - 1] = 0;
    return -36;
}

static int collect_user_strings(const char *const src[],
                                char dst[][OA_ARG_LEN],
                                int max) {
    if (!src) {
        return 0;
    }
    int n = 0;
    for (; n < max; n++) {
        unsigned long ptr = 0;
        if (copy_from_user(&ptr, (const void *)(src + n), sizeof(ptr)) != 0) {
            return -14;
        }
        if (ptr == 0) {
            break;
        }
        if (copy_user_string(dst[n], OA_ARG_LEN, (const char *)ptr) != 0) {
            return -14;
        }
    }
    return n;
}

static unsigned long build_user_args(unsigned long top,
                                     int argc,
                                     int envc,
                                     unsigned long *argv_out,
                                     unsigned long *envp_out) {
    unsigned long ptr_bytes = (unsigned long)(argc + 1 + envc + 1) * 8UL;
    unsigned long str_bytes = 0;
    for (int i = 0; i < argc; i++) {
        str_bytes += arg_len(g_arg_strings[i]) + 1;
    }
    for (int i = 0; i < envc; i++) {
        str_bytes += arg_len(g_env_strings[i]) + 1;
    }
    unsigned long total = ptr_bytes + str_bytes;
    if (total + 64 > OA_USER_STACK_TOP - OA_USER_STACK_LO) {
        return 0;
    }
    unsigned long sp = (top - total) & ~15UL;
    unsigned long *ptrs = (unsigned long *)sp;
    unsigned long addr = sp + ptr_bytes;
    for (int i = 0; i < argc; i++) {
        unsigned long len = arg_len(g_arg_strings[i]) + 1;
        ptrs[i] = addr;
        memcpy((void *)addr, g_arg_strings[i], len);
        addr += len;
    }
    ptrs[argc] = 0;
    unsigned long *envs = (unsigned long *)(sp + (unsigned long)(argc + 1) * 8UL);
    for (int i = 0; i < envc; i++) {
        unsigned long len = arg_len(g_env_strings[i]) + 1;
        envs[i] = addr;
        memcpy((void *)addr, g_env_strings[i], len);
        addr += len;
    }
    envs[envc] = 0;
    *argv_out = sp;
    *envp_out = (unsigned long)envs;
    return sp;
}

static int posix_spawn_elf(const char *path, const char *const argv[],
                           const char *const envp[]) {
    int pid = process_current();
    if (pid <= 0 || !path || !path[0]) {
        return -22;
    }
    int argc = collect_user_strings(argv, g_arg_strings, OA_ARG_MAX);
    if (argc < 0) {
        return argc;
    }
    int envc = collect_user_strings(envp, g_env_strings, OA_ARG_MAX);
    if (envc < 0) {
        return envc;
    }

    int fd = vfs_open(pid, path, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    unsigned long total = 0;
    while (total < sizeof(g_exec_buf)) {
        long n = vfs_read(pid, fd, g_exec_buf + total,
                          sizeof(g_exec_buf) - total);
        if (n < 0) {
            vfs_close(pid, fd);
            return (int)n;
        }
        if (n == 0) {
            break;
        }
        total += (unsigned long)n;
    }
    vfs_close(pid, fd);
    if (total == 0) {
        return -22;
    }

    oa_aspace_t prev = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        return -12;
    }
    if (aspace_switch(space) != 0) {
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    int rc = loader_load(g_exec_buf, total, &image);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    if (rc != 0) {
        if (prev) {
            aspace_switch(prev);
        }
        aspace_destroy(space);
        return rc;
    }
    aspace_protect_code(space);
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    unsigned long sp = build_user_args(OA_USER_STACK_TOP, argc, envc,
                                       &argv_va, &envp_va);
    if (sp == 0) {
        if (prev) {
            aspace_switch(prev);
        }
        aspace_destroy(space);
        return -7;
    }
    if (prev) {
        aspace_switch(prev);
    }
    int child = process_create_user((void (*)(void *))image.entry, 0,
                                    (void *)sp, space);
    if (child < 0) {
        aspace_destroy(space);
        return child;
    }
    process_set_user_args(child, (unsigned long)argc, argv_va, envp_va);
    oa_aspace_t parent = aspace_current();
    if (aspace_switch(space) == 0) {
        *(volatile unsigned long *)OA_USER_STACK_TOP =
            0x5000UL + (unsigned long)child;
        aspace_switch(parent);
    }
    return child;
}

static int posix_exec_elf(const char *path, const char *const argv[],
                          const char *const envp[]) {
    int pid = process_current();
    if (pid <= 0 || !path || !path[0]) {
        return -22;
    }
    int argc = collect_user_strings(argv, g_arg_strings, OA_ARG_MAX);
    if (argc < 0) {
        return argc;
    }
    int envc = collect_user_strings(envp, g_env_strings, OA_ARG_MAX);
    if (envc < 0) {
        return envc;
    }
    int fd = vfs_open(pid, path, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    unsigned long total = 0;
    while (total < sizeof(g_exec_buf)) {
        long n = vfs_read(pid, fd, g_exec_buf + total,
                          sizeof(g_exec_buf) - total);
        if (n < 0) {
            vfs_close(pid, fd);
            return (int)n;
        }
        if (n == 0) {
            break;
        }
        total += (unsigned long)n;
    }
    vfs_close(pid, fd);
    if (total == 0) {
        return -22;
    }

    oa_aspace_t old = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        return -12;
    }
    if (aspace_switch(space) != 0) {
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    int rc = loader_load(g_exec_buf, total, &image);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    if (rc != 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return rc;
    }
    aspace_protect_code(space);
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    unsigned long sp = build_user_args(OA_USER_STACK_TOP, argc, envc,
                                       &argv_va, &envp_va);
    if (sp == 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -7;
    }
    *(volatile unsigned long *)OA_USER_STACK_TOP = 0x5000UL + (unsigned long)pid;
    if (process_set_aspace(pid, space) != 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -22;
    }
    void *uf = process_frame(pid);
    if (!uf) {
        process_set_aspace(pid, old);
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -22;
    }
    if (old) {
        aspace_destroy(old);
    }
    context_frame_set(uf, OA_CONTEXT_REG_ARG0, (unsigned long)argc);
    context_frame_set(uf, OA_CONTEXT_REG_ARG1, argv_va);
    context_frame_set(uf, OA_CONTEXT_REG_ARG2, envp_va);
    context_frame_set(uf, OA_CONTEXT_REG_FP, 0);
    context_frame_set(uf, OA_CONTEXT_REG_LR, 0);
    context_frame_set(uf, OA_CONTEXT_REG_PC, image.entry);
    context_frame_set(uf, OA_CONTEXT_REG_PSR, 0);
    context_frame_set(uf, OA_CONTEXT_REG_SP, sp);
    g_exec_pending = 1;
    return 0;
}

static long posix_spawn(long path, long argv, long envp, long stdin_fd, long stdout_fd, long stderr_fd) {
    char pathbuf[64];
    int rc = copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    int parent = process_current();
    int child = posix_spawn_elf(pathbuf,
                                (const char *const *)argv,
                                (const char *const *)envp);
    if (child < 0) {
        return child;
    }
    mmap_meta_clear(child);
    if (valid_pipe_pid(child)) {
        P_SIG_PENDING(child) = 0;
        P_SIG_BLOCKED(child) = 0;
        for (int sig = 0; sig < 32; sig++) {
            P_SIG_HANDLERS(child)[sig] = 0;
        }
        for (int fd = 0; fd < 3; fd++) {
            P_REDIRECT(child)[fd] = -1;
        }
        if (stdin_fd >= 0) {
            int fd = spawn_dup_fd(child, parent, (int)stdin_fd);
            if (fd >= 0) {
                P_REDIRECT(child)[0] = fd;
            }
        }
        if (stdout_fd >= 0) {
            int fd = spawn_dup_fd(child, parent, (int)stdout_fd);
            if (fd >= 0) {
                P_REDIRECT(child)[1] = fd;
                P_REDIRECT(child)[2] = fd;
            }
        }
        if (stderr_fd >= 0) {
            int fd = spawn_dup_fd(child, parent, (int)stderr_fd);
            if (fd >= 0) {
                P_REDIRECT(child)[2] = fd;
            }
        }
    }
    return child;
}

static long posix_pipe(long fds_ptr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!valid_pipe_pid(pid) || !fds_ptr) {
        return -22;
    }
    int index = -1;
    for (int i = 0; i < OA_PIPE_MAX; i++) {
        if (!g_pipes[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        return -24;
    }
    oa_pipe_t *pipe = &g_pipes[index];
    pipe->used = 1;
    pipe->readers = 1;
    pipe->writers = 1;
    pipe->head = 0;
    pipe->tail = 0;
    pipe->count = 0;
    int read_fd = pipe_alloc_fd(pid, index, 0);
    int write_fd = pipe_alloc_fd(pid, index, 1);
    if (read_fd < 0 || write_fd < 0) {
        if (read_fd >= 0) {
            pipe_close_fd(pid, read_fd);
        }
        if (write_fd >= 0) {
            pipe_close_fd(pid, write_fd);
        }
        pipe->used = 0;
        return -24;
    }
    int fds[2] = {read_fd, write_fd};
    if (copy_to_user((void *)fds_ptr, fds, sizeof(fds)) != 0) {
        pipe_close_fd(pid, read_fd);
        pipe_close_fd(pid, write_fd);
        pipe->used = 0;
        return -14;
    }
    return 0;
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
    int pid = process_current();
    int code = posix_exec_elf(pathbuf,
                                (const char *const *)argv,
                                (const char *const *)envp);
    if (code == 0 && valid_pipe_pid(pid)) {
        mmap_meta_clear(pid);
        P_SIG_PENDING(pid) = 0;
        P_SIG_BLOCKED(pid) = 0;
        for (int sig = 0; sig < 32; sig++) {
            P_SIG_HANDLERS(pid)[sig] = 0;
        }
    }
    return code;
}

static long posix_fork(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int parent = process_current();
    if (parent <= 0) {
        return -22;
    }
    oa_aspace_t space = aspace_clone(aspace_current());
    if (!space) {
        return -12;
    }
    int child = process_fork(parent, space);
    if (child < 0) {
        aspace_destroy(space);
        return child;
    }
    mmap_meta_clear(child);
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        oa_mmap_meta_t *meta = &P_MMAP_META(parent)[i];
        if (!meta->used) {
            continue;
        }
        int dup = vfs_dup(parent, child, meta->fd);
        if (dup >= 0) {
            P_MMAP_META(child)[i] = *meta;
            P_MMAP_META(child)[i].fd = dup;
        }
    }
    if (valid_pipe_pid(child)) {
        P_SIG_PENDING(child) = 0;
        P_SIG_BLOCKED(child) = P_SIG_BLOCKED(parent);
        for (int sig = 0; sig < 32; sig++) {
            P_SIG_HANDLERS(child)[sig] = P_SIG_HANDLERS(parent)[sig];
        }
    }
    int map[32];
    for (int i = 0; i < 32; i++) {
        map[i] = -1;
    }
    for (int fd = 3; fd < 16; fd++) {
        int copy = vfs_dup(parent, child, fd);
        if (copy >= 0) {
            map[fd] = copy;
        }
    }
    for (int slot = 0; slot < OA_PIPE_SLOTS; slot++) {
        if (P_PIPE_FDS(parent)[slot].used) {
            int fd = OA_PIPE_FD_BASE + slot;
            int copy = pipe_dup_fd(child, parent, fd);
            if (copy >= 0) {
                map[fd] = copy;
            }
        }
    }
    vfs_copy_cwd(parent, child);
    for (int fd = 0; fd < 3; fd++) {
        int target = P_REDIRECT(parent)[fd];
        if (target >= 0 && target < 32 && map[target] >= 0) {
            P_REDIRECT(child)[fd] = map[target];
        } else {
            P_REDIRECT(child)[fd] = -1;
        }
    }
    return child;
}

static void terminate_current(int status, const char *reason) {
    int pid = process_current();
    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] ");
    serial_puts(reason);
    serial_putc('\n');
    oa_aspace_t old_space = process_aspace(pid);
    posix_process_cleanup(pid);
    process_exit(pid, status);
    int next = posix_pick_next(pid);

    if (next > 0) {
        void *next_frame = process_switch_to(next);
        if (old_space) {
            aspace_destroy(old_space);
        }
        process_reap_orphans();
        posix_deliver_signal((unsigned long *)next_frame);
        syscall_set_switch_frame(next_frame);
        return;
    }

    int others = process_count();
    oa_process_info_t info;
    if (process_info(pid, &info) == 0) {
        others--;
    }
    if (others == 0) {
        serial_puts("[oa] all processes exited\n");
    }
    for (oa_pid_t p = process_first(); p > 0; p = process_next(p)) {
        int code = process_exit_code(p);
        if (code >= 0) {
            serial_puts("[pid ");
            serial_putu((unsigned long long)p);
            serial_puts("] code ");
            serial_putu((unsigned long long)code);
            serial_putc('\n');
        }
    }
    posix_idle_release(old_space);
}

static long posix_exit(long status, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    terminate_current((int)status, "exit");
    return 0;
}

int posix_init(void) {
    aspace_set_fill(posix_mmap_fill);
    for (int i = 0; i < OA_PIPE_MAX; i++) {
        g_pipes[i].used = 0;
    }
    memset(g_procs, 0, sizeof(g_procs));
    vfs_init();
    syscall_register(SYS_PID, posix_pid);
    syscall_register(SYS_TICKS, posix_ticks);
    syscall_register(SYS_POWEROFF, posix_poweroff);
    syscall_register(SYS_PS, posix_ps);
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
    syscall_register(SYS_PIPE, posix_pipe);
    syscall_register(SYS_FORK, posix_fork);
    syscall_register(SYS_MUNMAP, posix_munmap);
    syscall_register(SYS_KILL, posix_kill);
    syscall_register(SYS_DUP, posix_dup);
    syscall_register(SYS_DUP2, posix_dup2);
    syscall_register(SYS_WAIT_NOHANG, posix_wait_nohang);
    syscall_register(SYS_SIGACTION, posix_sigaction);
    syscall_register(SYS_SIGRETURN, posix_sigreturn);
    syscall_register(SYS_SIGPROCMASK, posix_sigprocmask);
    syscall_register(SYS_MPROTECT, posix_mprotect);
    syscall_register(SYS_MSYNC, posix_msync);
    syscall_register(SYS_FSTAT, posix_fstat);
    syscall_register(SYS_GETCPU, posix_getcpu);
    syscall_register(SYS_SETAFFINITY, posix_setaffinity);
    syscall_register(SYS_EXIT, posix_exit);
    return 0;
}
