/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "posix_proc.h"
#include "posix_core.h"
#include "posix_pipe.h"
#include "posix_mmap.h"
#include "posix_signal.h"
#include "process.h"
#include "aspace.h"
#include "loader.h"
#include "vfs.h"
#include "context.h"
#include "timer.h"
#include "serial.h"
#include "cpu.h"
#include "smp.h"
#include "usercopy.h"

void *memset(void *dst, int c, unsigned long n);
void *memcpy(void *dst, const void *src, unsigned long n);

static void posix_code_sync(void) {
#if defined(__aarch64__) && !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
#endif
}

#define OA_USER_STACK_LO 0x48200000UL
#define OA_USER_STACK_HI 0x48400000UL
#define OA_USER_STACK_TOP OA_USER_STACK_HI
#ifndef OA_EXEC_BUF_SIZE
#define OA_EXEC_BUF_SIZE (2UL * 1024UL * 1024UL)
#endif
#define OA_ARG_MAX 8
#define OA_ARG_LEN 96

static unsigned char g_exec_buf[OA_EXEC_BUF_SIZE] __attribute__((aligned(16)));
static char g_arg_strings[OA_ARG_MAX][OA_ARG_LEN];
static char g_env_strings[OA_ARG_MAX][OA_ARG_LEN];
static int g_exec_pending;
static unsigned long long g_user_tick;
static int g_user_tick_pid;


long posix_proc_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)cpu_id();
}

long posix_proc_setaffinity(long pid, long cpu, long a2, long a3, long a4,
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

long posix_proc_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return process_current();
}


int posix_proc_take_exec_pending(void) {
    int pending = g_exec_pending;
    g_exec_pending = 0;
    return pending;
}



long posix_proc_pid(long ptr, long a1, long a2, long a3, long a4, long a5) {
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

long posix_proc_ticks(long a0, long a1, long a2, long a3, long a4, long a5) {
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

long posix_proc_ps(long buf, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return -22;
    }
    char kbuf[512];
    int max = (int)sizeof(kbuf);
    int pos = ps_append(kbuf, 0, max, "PID PPID STATE    NAME       EXIT\n");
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
        pos = ps_append(kbuf, pos, max, info.name[0] ? info.name : "-");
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

long posix_proc_poweroff(long a0, long a1, long a2, long a3, long a4,
                           long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    serial_puts("[oa] poweroff\n");
    smp_system_poweroff();
    cpu_halt();
}

long posix_proc_wait(long pid, long a1, long a2, long a3, long a4, long a5) {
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
        process_block(current, pid > 0 ? (int)pid : (oa_pid_t)-1);
        int next = posix_core_pick_next(current);
        if (next > 0) {
            void *next_frame = process_switch_to(next);
            posix_core_switch_frame(next_frame);
            return 0;
        }
        posix_core_idle_release(0);
        return 0;
    }
    return child;
}

long posix_proc_wait_nohang(long pid, long a1, long a2, long a3, long a4, long a5) {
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

#if defined(__wasm__)
/* Cooperative wasm parking: a foreground desktop child renders once, then
 * blocks itself in the process table and hands control back to a waiting
 * parent.  Input arrival resumes that blocked process through
 * posix_proc_resume_blocked().  On preemptive targets resident apps block in
 * their normal event syscalls instead, so these helpers are wasm-only. */
int posix_proc_park_current(void) {
    int pid = process_current();
    if (pid <= 0) {
        return 0;
    }
    oa_process_info_t info;
    int parent = 0;
    if (process_info((oa_pid_t)pid, &info) == 0) {
        parent = info.parent;
    }
    if (process_block((oa_pid_t)pid, 0) != 0) {
        return 0;
    }
    int parent_waiting = 0;
    if (parent > 0) {
        oa_process_info_t pinfo;
        parent_waiting = process_info((oa_pid_t)parent, &pinfo) == 0 &&
                         pinfo.state == 2;
        if (parent_waiting) {
            (void)process_set_result((oa_pid_t)parent, 0);
            (void)process_wake((oa_pid_t)parent);
            context_wasm_note_handoff_result(0);
        }
        (void)process_switch_to((oa_pid_t)parent);
    }
    return parent_waiting;
}

int posix_proc_resume_blocked(void) {
    int self = process_current();
    int target = 0;
    for (oa_pid_t pid = process_first(); pid > 0;
         pid = process_next(pid)) {
        if ((int)pid == self) {
            continue;
        }
        oa_process_info_t info;
        if (process_info(pid, &info) != 0) {
            continue;
        }
        if (info.state == 2 || info.state == 4) {
            target = (int)pid;
            break;
        }
    }
    if (target <= 0) {
        return 0;
    }
    oa_process_info_t info;
    if (process_info((oa_pid_t)target, &info) != 0) {
        return 0;
    }
    if (info.state == 4) {
        (void)process_continue((oa_pid_t)target);
    } else {
        (void)process_wake((oa_pid_t)target);
    }
    if (!process_switch_to((oa_pid_t)target)) {
        return 0;
    }
    context_wasm_run();
    return 1;
}
#endif

static const char *proc_basename(const char *path) {
    const char *base = path;
    if (!path) {
        return "";
    }
    for (const char *p = path; *p; p++) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    return base;
}

static int spawn_dup_fd(int child, int parent, int fd) {
    if (posix_pipe_is_fd(fd)) {
        return posix_pipe_dup(child, parent, fd);
    }
    if (fd >= 3) {
        return vfs_dup(parent, child, fd);
    }
    return -22;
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
    posix_code_sync();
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
    process_set_name((oa_pid_t)child, proc_basename(path));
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
    posix_code_sync();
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

long posix_proc_spawn(long path, long argv, long envp, long stdin_fd, long stdout_fd, long stderr_fd) {
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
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
    posix_mmap_cleanup(child);
    if (posix_core_pid_valid(child)) {
        posix_signal_reset_exec(child);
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

long posix_proc_execve(long path, long argv, long envp, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    int pid = process_current();
    int code = posix_exec_elf(pathbuf,
                                (const char *const *)argv,
                                (const char *const *)envp);
    if (code == 0 && posix_core_pid_valid(pid)) {
        process_set_name((oa_pid_t)pid, proc_basename(pathbuf));
        posix_mmap_cleanup(pid);
        posix_signal_reset_exec(pid);
    }
    return code;
}

long posix_proc_fork(long a0, long a1, long a2, long a3, long a4, long a5) {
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
    posix_mmap_cleanup(child);
    posix_mmap_fork(parent, child);
    posix_signal_fork(parent, child);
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
    for (int slot = 0; slot < OA_POSIX_PIPE_SLOTS; slot++) {
        if (P_PIPE_FDS(parent)[slot].used) {
            int fd = OA_POSIX_PIPE_FD_BASE + slot;
            int copy = posix_pipe_dup(child, parent, fd);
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
    posix_core_cleanup_process(pid);
    process_exit(pid, status);
    int next = posix_core_pick_next(pid);

    if (next > 0) {
        void *next_frame = process_switch_to(next);
        if (old_space) {
            aspace_destroy(old_space);
        }
        process_reap_orphans();
        posix_core_switch_frame(next_frame);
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
    posix_core_idle_release(old_space);
}

long posix_proc_exit(long status, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    terminate_current((int)status, "exit");
    return 0;
}

int posix_proc_init(void) {
    g_exec_pending = 0;
    posix_core_set_exit_hook(terminate_current);
    return 0;
}
