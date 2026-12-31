/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for the monolithic POSIX memory handlers.
 */

#include <stdio.h>
#include <string.h>

#include "mono_posix.h"
#include "mono_syscall.h"
#include "aspace.h"
#include "context.h"
#include "loader.h"
#include "pmm.h"
#include "process_mt.h"
#include "signal_mt.h"
#include "thread.h"
#include "timer.h"
#include "irq.h"
#include "usercopy.h"
#include "serial.h"

typedef struct {
    int type;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    unsigned long ino;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} test_stat_t;

typedef struct {
    int type;
    char name[256];
} test_dirent_t;

#define TEST_MAP_PRIVATE 0x02
#define TEST_MAP_ANONYMOUS 0x20

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static mono_syscall_fn g_handlers[OA_MONO_SYSCALL_MAX];

int mono_syscall_register(unsigned int nr, mono_syscall_fn fn) {
    if (nr >= OA_MONO_SYSCALL_MAX || !fn) {
        return -22;
    }
    g_handlers[nr] = fn;
    return 0;
}

void *mono_syscall_current_frame(void) {
    return 0;
}

static long dispatch(unsigned int nr, long a0, long a1, long a2,
                     long a3, long a4, long a5) {
    if (nr >= OA_MONO_SYSCALL_MAX || !g_handlers[nr]) {
        return -38;
    }
    return g_handlers[nr](a0, a1, a2, a3, a4, a5);
}

/* ---- pmm / thread / usercopy / serial stubs ---------------------------- */
static unsigned char g_pmm_pool[2048][4096] __attribute__((aligned(4096)));
static int g_pmm_next;

void *pmm_alloc(void) {
    if (g_pmm_next >= 2048) {
        return 0;
    }
    return g_pmm_pool[g_pmm_next++];
}

void *pmm_alloc_contiguous(unsigned long pages) {
    if (pages == 0 || g_pmm_next + (int)pages > 2048) {
        return 0;
    }
    void *base = g_pmm_pool[g_pmm_next];
    g_pmm_next += (int)pages;
    return base;
}

void *pmm_alloc_contiguous_aligned(unsigned long pages,
                                   unsigned long align_pages) {
    (void)align_pages;
    return pmm_alloc_contiguous(pages);
}

void pmm_free(void *page) {
    (void)page;
}

void pmm_retain_page(unsigned long page) {
    (void)page;
}

void pmm_release_page(unsigned long page) {
    (void)page;
}

unsigned long aspace_translate(oa_aspace_t space, unsigned long va) {
    (void)space;
    (void)va;
    return 0;
}

int futex_cancel_tid(int tid) {
    (void)tid;
    return 0;
}

int futex_interrupt_tid(int tid) {
    (void)tid;
    return 0;
}

int futex_remove_pid(int pid) {
    (void)pid;
    return 0;
}

unsigned int timer_freq(void) {
    return 100;
}

unsigned long long timer_ticks(void) {
    return 0;
}

static oa_timer_handler_t g_timer_handler;
static void *g_timer_arg;

int timer_set_handler(oa_timer_handler_t handler, void *arg) {
    g_timer_handler = handler;
    g_timer_arg = arg;
    return 0;
}

static oa_irq_end_hook_t g_irq_end_hook;
static void *g_irq_end_hook_arg;

int irq_set_end_hook(oa_irq_end_hook_t fn, void *arg) {
    g_irq_end_hook = fn;
    g_irq_end_hook_arg = arg;
    return 0;
}

unsigned long pmm_page_size(void) {
    return 4096;
}

oa_aspace_t aspace_create(void) {
    return 0;
}

int aspace_switch(oa_aspace_t space) {
    (void)space;
    return -22;
}

int aspace_protect_code(oa_aspace_t space) {
    (void)space;
    return -22;
}

int loader_load(const void *image, unsigned long size,
                oa_loaded_image_t *out) {
    (void)image;
    (void)size;
    (void)out;
    return -22;
}

void *thread_frame(oa_tid_t tid) {
    (void)tid;
    return 0;
}

int context_frame_set(void *frame, unsigned int reg, unsigned long value) {
    (void)frame;
    (void)reg;
    (void)value;
    return 0;
}

int process_mt_set_aspace(process_mt_pid_t pid, void *space) {
    (void)pid;
    (void)space;
    return 0;
}

oa_tid_t thread_current(void) {
    return 1;
}

oa_tid_t thread_first(void) {
    return 1;
}

oa_tid_t thread_next(oa_tid_t tid) {
    (void)tid;
    return 0;
}

int thread_info(oa_tid_t tid, oa_thread_info_t *info) {
    if (!info || tid != 1) {
        return OA_THREAD_EINVAL;
    }
    memset(info, 0, sizeof(*info));
    info->flags = OA_THREAD_FLAG_USER;
    return OA_THREAD_OK;
}

#define TEST_PTRS 64
typedef struct {
    long token;
    unsigned char *ptr;
    unsigned long size;
} test_ptr_t;
static test_ptr_t g_test_ptrs[TEST_PTRS];
static int g_test_ptr_count;

static long test_ptr_arg(const void *ptr, unsigned long size) {
    if (g_test_ptr_count >= TEST_PTRS) {
        return 0;
    }
    long token = 0x70000000L + (long)g_test_ptr_count * 0x10000L;
    g_test_ptrs[g_test_ptr_count].token = token;
    g_test_ptrs[g_test_ptr_count].ptr = (unsigned char *)ptr;
    g_test_ptrs[g_test_ptr_count].size = size;
    g_test_ptr_count++;
    return token;
}

static void *test_ptr_decode(long addr, unsigned long len) {
    for (int i = 0; i < g_test_ptr_count; i++) {
        test_ptr_t *slot = &g_test_ptrs[i];
        if (addr < slot->token) {
            continue;
        }
        unsigned long off = (unsigned long)(addr - slot->token);
        if (off <= slot->size && len <= slot->size - off) {
            return slot->ptr + off;
        }
    }
    return 0;
}

int user_range_ok(const void *ptr, unsigned long len) {
    return test_ptr_decode((long)(unsigned long)ptr, len) != 0;
}

int copy_from_user(void *dst, const void *src, unsigned long len) {
    void *p = test_ptr_decode((long)(unsigned long)src, len);
    if (!dst || !p) {
        return -14;
    }
    memcpy(dst, p, len);
    return 0;
}

int copy_to_user(void *dst, const void *src, unsigned long len) {
    void *p = test_ptr_decode((long)(unsigned long)dst, len);
    if (!p || !src) {
        return -14;
    }
    memcpy(p, src, len);
    return 0;
}

void serial_write(const char *s, unsigned long len) {
    (void)s;
    (void)len;
}

int serial_getc(void) {
    return -1;
}

static int g_space_token;
static int g_space_valid = 1;
static unsigned long g_mmap_va = 0x48600000UL;
static unsigned long g_alloc_pages;
static int g_alloc_calls;
static int g_private_rc;
static unsigned long g_private_size;
static int g_private_calls;
static int g_protect_rc;
static unsigned long g_protect_size;
static unsigned long g_protect_prot;
static int g_protect_calls;
static int g_unmap_rc;
static unsigned long g_unmap_va;
static unsigned long g_unmap_size;
static int g_unmap_calls;

oa_aspace_t aspace_current(void) {
    return g_space_valid ? &g_space_token : 0;
}

unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages) {
    if (space != &g_space_token || pages == 0 ||
        pages > OA_USER_MMAP_SIZE / 4096UL) {
        return 0;
    }
    g_alloc_calls++;
    g_alloc_pages = pages;
    return g_mmap_va;
}

int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared) {
    (void)space;
    (void)va;
    (void)pa;
    (void)prot;
    (void)shared;
    return 0;
}

int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size) {
    (void)space;
    (void)va;
    g_private_calls++;
    g_private_size = size;
    return g_private_rc;
}

int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot) {
    (void)space;
    (void)va;
    g_protect_calls++;
    g_protect_size = size;
    g_protect_prot = prot;
    return g_protect_rc;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    g_unmap_calls++;
    g_unmap_va = va;
    g_unmap_size = size;
    return g_unmap_rc;
}

static void reset_stubs(void) {
    g_space_valid = 1;
    g_mmap_va = 0x48600000UL;
    g_alloc_pages = 0;
    g_alloc_calls = 0;
    g_private_rc = 0;
    g_private_size = 0;
    g_private_calls = 0;
    g_protect_rc = 0;
    g_protect_size = 0;
    g_protect_prot = 0;
    g_protect_calls = 0;
    g_unmap_rc = 0;
    g_unmap_va = 0;
    g_unmap_size = 0;
    g_unmap_calls = 0;
}

process_mt_pid_t process_mt_current(void) {
    return 1;
}

static int g_child_space_token;

void *process_mt_aspace(process_mt_pid_t pid) {
    return pid == 1 ? &g_space_token : 0;
}

oa_aspace_t aspace_clone(oa_aspace_t space) {
    return space == &g_space_token ? &g_child_space_token : 0;
}

int aspace_destroy(oa_aspace_t space) {
    (void)space;
    return 0;
}

process_mt_pid_t process_mt_fork(process_mt_pid_t parent, void *aspace) {
    (void)parent;
    return aspace ? 2 : -22;
}

int process_mt_set_result(process_mt_pid_t pid, unsigned long value) {
    (void)pid;
    (void)value;
    return 0;
}

int process_mt_info(process_mt_pid_t pid, process_mt_info_t *info) {
    if (!info || pid <= 0) {
        return -22;
    }
    memset(info, 0, sizeof(*info));
    info->pid = pid;
    return 0;
}

static unsigned long g_test_signal_pending;
static int g_test_signal_sender[OA_SIGNAL_MT_NSIG];

int signal_mt_init(void) {
    return 0;
}

int signal_mt_process_create(signal_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int signal_mt_process_fork(signal_mt_pid_t parent_pid,
                           signal_mt_pid_t child_pid) {
    (void)parent_pid;
    (void)child_pid;
    return 0;
}

int signal_mt_process_remove(signal_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int signal_mt_process_send_info(signal_mt_pid_t pid, int sig, int sender,
                                int code, long long value) {
    (void)pid;
    (void)code;
    (void)value;
    if (sig <= 0 || sig > OA_SIGNAL_MT_NSIG) {
        return OA_SIGNAL_MT_EINVAL;
    }
    g_test_signal_pending |= 1UL << (sig - 1);
    g_test_signal_sender[sig - 1] = sender;
    return 0;
}

int signal_mt_process_send(signal_mt_pid_t pid, int sig, int sender) {
    return signal_mt_process_send_info(pid, sig, sender, 0, 0);
}

int signal_mt_process_send_sigqueue(signal_mt_pid_t pid, int sig, int sender,
                                    long long value) {
    return signal_mt_process_send_info(pid, sig, sender, -1, value);
}

int signal_mt_process_take_info(signal_mt_pid_t pid, unsigned long mask,
                                int *sig, int *sender, int *code,
                                long long *value) {
    (void)pid;
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    if (code) {
        *code = 0;
    }
    if (value) {
        *value = 0;
    }
    for (int i = 0; i < OA_SIGNAL_MT_NSIG; i++) {
        unsigned long bit = 1UL << i;
        if ((g_test_signal_pending & mask & bit) == 0) {
            continue;
        }
        g_test_signal_pending &= ~bit;
        if (sig) {
            *sig = i + 1;
        }
        if (sender) {
            *sender = g_test_signal_sender[i];
        }
        g_test_signal_sender[i] = 0;
        return 0;
    }
    return 0;
}

int signal_mt_process_take(signal_mt_pid_t pid, unsigned long mask, int *sig,
                           int *sender) {
    return signal_mt_process_take_info(pid, mask, sig, sender, 0, 0);
}

int signal_mt_process_clear(signal_mt_pid_t pid) {
    (void)pid;
    g_test_signal_pending = 0;
    memset(g_test_signal_sender, 0, sizeof(g_test_signal_sender));
    return 0;
}

int signal_mt_process_set_blocked(signal_mt_pid_t pid, unsigned long mask) {
    (void)pid;
    (void)mask;
    return 0;
}

int signal_mt_process_is_blocked(signal_mt_pid_t pid, int sig) {
    (void)pid;
    (void)sig;
    return 0;
}

int signal_mt_process_deliverable(signal_mt_pid_t pid, int sig) {
    (void)pid;
    return sig > 0 && sig <= OA_SIGNAL_MT_NSIG;
}

int signal_mt_thread_set_blocked(signal_mt_tid_t tid, unsigned long mask) {
    (void)tid;
    (void)mask;
    return 0;
}

int signal_mt_thread_is_blocked(signal_mt_tid_t tid, int sig) {
    (void)tid;
    (void)sig;
    return 0;
}

int signal_mt_thread_send(signal_mt_tid_t tid, int sig, int sender) {
    (void)tid;
    (void)sig;
    (void)sender;
    return 0;
}

int signal_mt_thread_send_info(signal_mt_tid_t tid, int sig, int sender,
                               int code, long long value) {
    (void)tid;
    (void)sig;
    (void)sender;
    (void)code;
    (void)value;
    return 0;
}

int signal_mt_thread_take(signal_mt_tid_t tid, int *sig, int *sender) {
    (void)tid;
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    return 0;
}

int signal_mt_thread_take_mask(signal_mt_tid_t tid, unsigned long mask,
                               int *sig, int *sender) {
    (void)tid;
    (void)mask;
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    return 0;
}

int signal_mt_thread_take_info(signal_mt_tid_t tid, int *sig, int *sender,
                               int *code, long long *value) {
    (void)tid;
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    if (code) {
        *code = 0;
    }
    if (value) {
        *value = 0;
    }
    return 0;
}

int signal_mt_thread_take_info_mask(signal_mt_tid_t tid, unsigned long mask,
                                    int *sig, int *sender, int *code,
                                    long long *value) {
    (void)tid;
    (void)mask;
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    if (code) {
        *code = 0;
    }
    if (value) {
        *value = 0;
    }
    return 0;
}

int signal_mt_thread_clear(signal_mt_tid_t tid) {
    (void)tid;
    return 0;
}

int signal_mt_thread_copy(signal_mt_tid_t from_tid, signal_mt_tid_t to_tid) {
    (void)from_tid;
    (void)to_tid;
    return 0;
}

int signal_mt_thread_deliverable(signal_mt_tid_t tid) {
    (void)tid;
    return 0;
}

static int g_test_exec_pending;

int process_mt_mark_exec(process_mt_pid_t pid) {
    (void)pid;
    g_test_exec_pending = 1;
    return 0;
}

int process_mt_take_exec(process_mt_pid_t pid) {
    (void)pid;
    int pending = g_test_exec_pending;
    g_test_exec_pending = 0;
    return pending;
}

int process_mt_continue(process_mt_pid_t pid) {
    (void)pid;
    return 0;
}

process_mt_pid_t process_mt_first(void) {
    return 0;
}

process_mt_pid_t process_mt_next(process_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int process_mt_getpgid(process_mt_pid_t pid) {
    (void)pid;
    return 1;
}

int process_mt_getsid(process_mt_pid_t pid) {
    (void)pid;
    return 1;
}

int process_mt_reap_orphans(void) {
    return 0;
}

int process_mt_set_cleanup_hook(process_mt_cleanup_hook_t fn) {
    (void)fn;
    return 0;
}

int process_mt_set_nocldwait(process_mt_pid_t pid, int on) {
    (void)pid;
    (void)on;
    return 0;
}

int process_mt_set_sched_priority(int target, int priority) {
    (void)target;
    (void)priority;
    return 0;
}

int process_mt_set_uid(process_mt_pid_t pid, unsigned int uid) {
    (void)pid;
    (void)uid;
    return 0;
}

int process_mt_setpgid(process_mt_pid_t pid, process_mt_pid_t pgid) {
    (void)pid;
    (void)pgid;
    return 0;
}

int process_mt_setsid(process_mt_pid_t pid) {
    (void)pid;
    return 1;
}

int process_mt_stop_with_signal(process_mt_pid_t pid, int sig) {
    (void)pid;
    (void)sig;
    return 0;
}

process_mt_tid_t process_mt_thread_current(void) {
    return 1;
}

int process_mt_try_wait_opts(process_mt_pid_t pid, int *code, int options) {
    (void)options;
    if (pid <= 0) {
        return -22;
    }
    if (code) {
        *code = 0;
    }
    return pid;
}

unsigned int process_mt_uid(process_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int process_current(void) {
    return 0;
}

void *process_aspace(int pid) {
    (void)pid;
    return 0;
}

int process_mt_exit(process_mt_pid_t pid, int code) {
    (void)pid;
    (void)code;
    return 0;
}

process_mt_pid_t process_mt_try_wait(process_mt_pid_t pid, int *code) {
    if (pid <= 0) {
        return -22;
    }
    if (code) {
        *code = 0;
    }
    return pid;
}

static void test_file_handlers(void) {
    CHECK(g_handlers[OA_MONO_SYS_WRITE] != 0);
    CHECK(g_handlers[OA_MONO_SYS_OPEN] != 0);
    CHECK(g_handlers[OA_MONO_SYS_READ] != 0);
    CHECK(g_handlers[OA_MONO_SYS_CLOSE] != 0);
    CHECK(g_handlers[OA_MONO_SYS_STAT] != 0);
    CHECK(g_handlers[OA_MONO_SYS_FSTAT] != 0);
    CHECK(g_handlers[OA_MONO_SYS_GETDENTS] != 0);

    long p_test = test_ptr_arg("/test.txt", 11);
    long p_hello = test_ptr_arg("hello", 6);
    long p_abc = test_ptr_arg("abc", 4);
    test_stat_t st;
    long p_st = test_ptr_arg(&st, sizeof(st));
    long p_dir = test_ptr_arg("/dir", 6);
    long p_dir_file = test_ptr_arg("/dir/a.txt", 12);
    long p_root = test_ptr_arg("/", 2);

    long fd = dispatch(OA_MONO_SYS_OPEN, p_test,
                       64 | 512 | 2, 0, 0, 0, 0);
    CHECK(fd >= 3);
    CHECK(dispatch(OA_MONO_SYS_WRITE, fd, p_hello, 5, 0, 0, 0) == 5);
    CHECK(dispatch(OA_MONO_SYS_FSTAT, fd, p_st, 0, 0, 0, 0) == 0);
    CHECK(st.type == 1 && st.size == 5);
    CHECK(dispatch(OA_MONO_SYS_LSEEK, fd, 1, 0, 0, 0, 0) == 1);
    char buf[16];
    memset(buf, 0, sizeof(buf));
    long p_buf = test_ptr_arg(buf, sizeof(buf));
    CHECK(dispatch(OA_MONO_SYS_READ, fd, p_buf, 4, 0, 0, 0) == 4);
    CHECK(memcmp(buf, "ello", 4) == 0);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, fd, 0, 0, 0, 0, 0) == 0);

    CHECK(dispatch(OA_MONO_SYS_STAT, p_test, p_st,
                   0, 0, 0, 0) == 0);
    CHECK(st.type == 1 && st.size == 5);

    CHECK(dispatch(OA_MONO_SYS_MKDIR, p_dir, 0, 0, 0, 0, 0) == 0);
    long afd = dispatch(OA_MONO_SYS_OPEN, p_dir_file,
                        64 | 512 | 2, 0, 0, 0, 0);
    CHECK(afd >= 3);
    CHECK(dispatch(OA_MONO_SYS_WRITE, afd, p_abc, 3, 0, 0, 0) == 3);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, afd, 0, 0, 0, 0, 0) == 0);

    long dfd = dispatch(OA_MONO_SYS_OPEN, p_dir, 0, 0, 0, 0, 0);
    CHECK(dfd >= 3);
    test_dirent_t entries[2];
    memset(entries, 0, sizeof(entries));
    long p_entries = test_ptr_arg(entries, sizeof(entries));
    long n = dispatch(OA_MONO_SYS_GETDENTS, dfd, p_entries,
                      (long)sizeof(entries), 0, 0, 0);
    CHECK(n == (long)sizeof(test_dirent_t));
    CHECK(strcmp(entries[0].name, "a.txt") == 0);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, dfd, 0, 0, 0, 0, 0) == 0);

    char cwd[32];
    long p_cwd = test_ptr_arg(cwd, sizeof(cwd));
    CHECK(dispatch(OA_MONO_SYS_CHDIR, p_dir, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_GETCWD, p_cwd, sizeof(cwd),
                   0, 0, 0, 0) == 0);
    CHECK(strcmp(cwd, "/dir") == 0);
    CHECK(dispatch(OA_MONO_SYS_CHDIR, p_root, 0, 0, 0, 0, 0) == 0);

    long rfd = dispatch(OA_MONO_SYS_OPEN, p_test, 2, 0, 0, 0, 0);
    CHECK(rfd >= 3);
    long dupfd = dispatch(OA_MONO_SYS_DUP, rfd, 0, 0, 0, 0, 0);
    CHECK(dupfd >= 3 && dupfd != rfd);
    long dup2fd = dispatch(OA_MONO_SYS_DUP2, dupfd, dupfd + 1, 0, 0, 0, 0);
    CHECK(dup2fd == dupfd + 1);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, rfd, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, dupfd, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, dup2fd, 0, 0, 0, 0, 0) == 0);

    CHECK(dispatch(OA_MONO_SYS_UNLINK, p_dir_file,
                   0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_RMDIR, p_dir, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_UNLINK, p_test,
                   0, 0, 0, 0, 0) == 0);

    long p_t2 = test_ptr_arg("/t2.txt", 8);
    long p_r2 = test_ptr_arg("/r2.txt", 8);
    long p_abcdef = test_ptr_arg("abcdef", 7);
    fd = dispatch(OA_MONO_SYS_OPEN, p_t2, 64 | 512 | 2, 0, 0, 0, 0);
    CHECK(fd >= 3);
    CHECK(dispatch(OA_MONO_SYS_WRITE, fd, p_abcdef, 6, 0, 0, 0) == 6);
    CHECK(dispatch(OA_MONO_SYS_FTRUNCATE, fd, 3, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_FSTAT, fd, p_st, 0, 0, 0, 0) == 0);
    CHECK(st.size == 3);
    CHECK(dispatch(OA_MONO_SYS_CLOSE, fd, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_RENAME, p_t2, p_r2, 0, 0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_STAT, p_t2, p_st, 0, 0, 0, 0) == -2);
    CHECK(dispatch(OA_MONO_SYS_STAT, p_r2, p_st, 0, 0, 0, 0) == 0);
    CHECK(st.size == 3);
    CHECK(dispatch(OA_MONO_SYS_UNLINK, p_r2, 0, 0, 0, 0, 0) == 0);
}

int main(void) {
    CHECK(mono_posix_init() == 0);
    CHECK(g_timer_handler != 0);
    CHECK(g_irq_end_hook != 0);
    CHECK(g_irq_end_hook_arg == 0);
    CHECK(g_handlers[OA_MONO_SYS_MMAP] != 0);
    CHECK(g_handlers[OA_MONO_SYS_MUNMAP] != 0);
    CHECK(g_handlers[OA_MONO_SYS_MPROTECT] != 0);
    CHECK(g_handlers[OA_MONO_SYS_SIG_ASYNC_RETURN] != 0);
    CHECK(dispatch(OA_MONO_SYS_SIG_ASYNC_RETURN, 0, 0, 0, 0, 0, 0) == 0);
    CHECK(dispatch(127, 0, 0, 0, 0, 0, 0) == -38);

    /* Anonymous RW mmap allocates pages and backs them demand-paged. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192, OA_PROT_READ | OA_PROT_WRITE,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) ==
          (long)g_mmap_va);
    CHECK(g_alloc_calls == 1);
    CHECK(g_alloc_pages == 2);
    CHECK(g_private_calls == 1);
    CHECK(g_private_size == 8192);
    CHECK(g_protect_calls == 1);
    CHECK(g_protect_size == 8192);
    CHECK(g_protect_prot == (OA_PROT_READ | OA_PROT_WRITE));

    /* Read-only mmap applies protection after reserving the range. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, OA_PROT_READ,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) ==
          (long)g_mmap_va);
    CHECK(g_protect_calls == 1);
    CHECK(g_protect_size == 4096);
    CHECK(g_protect_prot == OA_PROT_READ);

    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 0, 0,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, -1, 0,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192,
                   OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -95);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192, 0,
                   TEST_MAP_PRIVATE, 3, 0) == -9);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, (long)OA_USER_MMAP_SIZE + 1,
                   0, TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -12);
    g_mmap_va = 0;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -12);
    g_space_valid = 0;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -22);

    /* Failures roll back a reserved range. */
    reset_stubs();
    g_private_rc = -12;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -12);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_size == 4096);
    reset_stubs();
    g_protect_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, OA_PROT_READ,
                   TEST_MAP_PRIVATE | TEST_MAP_ANONYMOUS, -1, 0) == -13);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_size == 4096);

    /* munmap requires alignment and rounds the length up to pages. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600001, 4096, 0, 0, 0, 0) ==
          -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 0, 0, 0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0, 4096, 0, 0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 4097, 0, 0, 0, 0) == 0);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_va == 0x48600000UL);
    CHECK(g_unmap_size == 8192);
    g_unmap_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 4096, 0, 0, 0, 0) ==
          -13);

    /* mprotect delegates to aspace_protect with W^X checks. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600001, 4096, OA_PROT_READ,
                   0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 0, OA_PROT_READ,
                   0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096, 0,
                   0, 0, 0) == 0);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096,
                   OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC,
                   0, 0, 0) == -95);
    CHECK(g_protect_calls == 1);
    CHECK(g_handlers[OA_MONO_SYS_BRK] != 0);
    CHECK(dispatch(OA_MONO_SYS_FORK, 0, 0, 0, 0, 0, 0) == 2);
    CHECK(g_handlers[OA_MONO_SYS_CHMOD] != 0);
    CHECK(g_handlers[OA_MONO_SYS_FCHMOD] != 0);
    CHECK(g_handlers[OA_MONO_SYS_CHOWN] != 0);
    CHECK(g_handlers[OA_MONO_SYS_LCHOWN] != 0);
    CHECK(g_handlers[OA_MONO_SYS_FCHOWN] != 0);
    CHECK(g_handlers[OA_MONO_SYS_FSYNC] != 0);
    int wait_code = -1;
    long p_wait_code = test_ptr_arg(&wait_code, sizeof(wait_code));
    CHECK(dispatch(OA_MONO_SYS_WAIT_PID, 2, p_wait_code, 0,
                   0, 0, 0) == 2);
    CHECK(wait_code == 0);
    CHECK(dispatch(OA_MONO_SYS_KILL, 0, 0, 0, 0, 0, 0) == -3);
    CHECK(g_handlers[OA_MONO_SYS_SIGNAL_TAKE] != 0);
    CHECK(g_handlers[OA_MONO_SYS_EXEC_TAKE] != 0);
    CHECK(dispatch(OA_MONO_SYS_KILL, 2, 10, 0, 0, 0, 0) == 0);
    long packed_sig = dispatch(OA_MONO_SYS_SIGNAL_TAKE,
                               (long)0xffffffffUL, 0, 0, 0, 0, 0);
    CHECK((packed_sig & 0xffL) == 10);
    CHECK((packed_sig >> 8) == 1);
    CHECK(dispatch(OA_MONO_SYS_SIGNAL_TAKE, (long)0xffffffffUL,
                   0, 0, 0, 0, 0) == 0);

    /* brk reserves one mmap-backed heap region per aspace. */
    reset_stubs();
    long heap_base = dispatch(OA_MONO_SYS_BRK, 0, 0, 0, 0, 0, 0);
    CHECK(heap_base == (long)g_mmap_va);
    CHECK(g_alloc_calls == 1);
    CHECK(g_alloc_pages == 256);
    CHECK(g_private_calls == 1);
    CHECK(g_private_size == 1024UL * 1024UL);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 4096, 0, 0, 0, 0, 0) ==
          heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base, 0, 0, 0, 0, 0) ==
          heap_base);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 4096, 0, 0, 0, 0, 0) ==
          heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 1024L * 1024L + 4096,
                   0, 0, 0, 0, 0) == heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base - 4096,
                   0, 0, 0, 0, 0) == heap_base + 4096);
    g_space_valid = 0;
    CHECK(dispatch(OA_MONO_SYS_BRK, 0, 0, 0, 0, 0, 0) == -22);
    g_space_valid = 1;

    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4097, OA_PROT_READ,
                   0, 0, 0) == 0);
    CHECK(g_protect_calls == 1);
    CHECK(g_protect_size == 8192);
    CHECK(g_protect_prot == OA_PROT_READ);
    g_protect_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096, OA_PROT_READ,
                   0, 0, 0) == -13);

    test_file_handlers();

    if (failures) {
        printf("syscall-mono-posix: %d test(s) failed\n", failures);
        return 1;
    }
    printf("syscall-mono-posix: all tests passed\n");
    return 0;
}
