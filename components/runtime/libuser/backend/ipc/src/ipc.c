/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

#define MK_CHUNK (MK_MSG_WORDS - 1) * sizeof(unsigned long)

static int g_console_ep = MK_EP_CONSOLE;
static int g_clock_ep = MK_EP_CLOCK;
#define OA_IPC_EP_CAP_SLOTS 32
static unsigned int g_ep_caps[OA_IPC_EP_CAP_SLOTS];

void mk_ipc_bind_cap(int ep, unsigned int cap) {
    if (ep > 0 && ep < OA_IPC_EP_CAP_SLOTS) {
        g_ep_caps[ep] = cap;
    }
}

static long ipc_call_sys(long ep, mk_msg_t *msg) {
    long result;
    do {
        result = mk_syscall6(MK_SYS_IPC_CALL, ep, (long)msg, 0, 0, 0, 0);
        if (result == MK_EAGAIN) {
            mk_yield();
        }
    } while (result == MK_EAGAIN);
    return result;
}

long mk_ipc_call_cap(int ep, unsigned int cap, mk_msg_t *msg) {
    if (msg) {
        msg->reserved = cap;
    }
    return ipc_call_sys(ep, msg);
}

void mk_console_set_endpoint(int ep) {
    if (ep > 0) {
        g_console_ep = ep;
    }
}

void mk_clock_set_endpoint(int ep) {
    if (ep > 0) {
        g_clock_ep = ep;
    }
}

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

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

__attribute__((weak)) int strncmp(const char *a, const char *b, unsigned long n) {
    while (n > 0 && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    if (n == 0) {
        return 0;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

long mk_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5) {
#if defined(__arm__) && !defined(__aarch64__)
    /* ARMv7-A syscall ABI: r7=number, r0..r5=args, r0=return value. */
    register long r0 asm("r0") = a0;
    register long r1 asm("r1") = a1;
    register long r2 asm("r2") = a2;
    register long r3 asm("r3") = a3;
    register long r4 asm("r4") = a4;
    register long r5 asm("r5") = a5;
    register long r7 asm("r7") = nr;
    asm volatile("svc #0"
                 : "+r"(r0)
                 : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
                 : "memory");
    return r0;
#else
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
#endif
}

long mk_ipc_call(int ep, mk_msg_t *msg) {
    if (msg && ep > 0 && ep < OA_IPC_EP_CAP_SLOTS && g_ep_caps[ep] != 0) {
        msg->reserved = g_ep_caps[ep];
    }
    return ipc_call_sys(ep, msg);
}

long mk_ipc_send(int ep, mk_msg_t *msg) {
    if (msg && ep > 0 && ep < OA_IPC_EP_CAP_SLOTS && g_ep_caps[ep] != 0) {
        msg->reserved = g_ep_caps[ep];
    }
    return mk_syscall6(MK_SYS_IPC_SEND, ep, (long)msg, 0, 0, 0, 0);
}

long mk_irq_attach(unsigned int role, unsigned long event_bit) {
    return mk_syscall6(MK_SYS_IRQ_ATTACH_ROLE, (long)role, (long)event_bit,
                       0, 0, 0, 0);
}

long mk_irq_attach_irq(unsigned int irq, unsigned long event_bit) {
    return mk_syscall6(MK_SYS_IRQ_ATTACH, (long)irq, (long)event_bit,
                       0, 0, 0, 0);
}

long mk_irq_detach(unsigned int role) {
    return mk_syscall6(MK_SYS_IRQ_DETACH_ROLE, (long)role, 0, 0, 0, 0, 0);
}

long mk_irq_detach_irq(unsigned int irq) {
    return mk_syscall6(MK_SYS_IRQ_DETACH, (long)irq, 0, 0, 0, 0, 0);
}

long mk_irq_revoke(unsigned int role) {
    return mk_syscall6(MK_SYS_IRQ_REVOKE_ROLE, (long)role, 0, 0, 0, 0, 0);
}

long mk_irq_revoke_irq(unsigned int irq) {
    return mk_syscall6(MK_SYS_IRQ_REVOKE, (long)irq, 0, 0, 0, 0, 0);
}

long mk_platform_irq(unsigned int role) {
    return mk_syscall6(MK_SYS_PLATFORM_IRQ, (long)role, 0, 0, 0, 0, 0);
}

long mk_cap_transfer(int target_pid, unsigned int token, unsigned int rights) {
    return mk_syscall6(MK_SYS_CAP_TRANSFER, (long)target_pid, (long)token,
                       (long)rights, 0, 0, 0);
}

long mk_cap_inspect(unsigned int token, unsigned int *kind,
                    unsigned int *object, unsigned int *rights) {
    return mk_syscall6(MK_SYS_CAP_INSPECT, (long)token, (long)kind,
                       (long)object, (long)rights, 0, 0);
}

long mk_cap_token(unsigned int kind, unsigned int object) {
    return mk_syscall6(MK_SYS_CAP_TOKEN, (long)kind, (long)object,
                       0, 0, 0, 0);
}

long mk_notify_create(unsigned int rights) {
    return mk_syscall6(MK_SYS_NOTIFY_CREATE, (long)rights, 0, 0, 0, 0, 0);
}

long mk_notify_grant(int target_pid, long id, unsigned int rights) {
    return mk_syscall6(MK_SYS_NOTIFY_GRANT, (long)target_pid, id,
                       (long)rights, 0, 0, 0);
}

long mk_notify_signal(long id, unsigned long bits) {
    return mk_syscall6(MK_SYS_NOTIFY_SIGNAL, id, (long)bits,
                       MK_NOTIFY_SIGNAL_WAKE_ALL, 0, 0, 0);
}

long mk_notify_signal_mode(long id, unsigned long bits, unsigned int mode) {
    return mk_syscall6(MK_SYS_NOTIFY_SIGNAL, id, (long)bits, (long)mode,
                       0, 0, 0);
}

long mk_notify_try_wait(long id, unsigned long mask) {
    return mk_syscall6(MK_SYS_NOTIFY_TRY_WAIT, id, (long)mask, 0, 0, 0, 0);
}

long mk_notify_wait(long id, unsigned long mask) {
    return mk_syscall6(MK_SYS_NOTIFY_WAIT, id, (long)mask, 0, 0, 0, 0);
}

long mk_notify_revoke(long id) {
    return mk_syscall6(MK_SYS_NOTIFY_REVOKE, id, 0, 0, 0, 0, 0);
}

long mk_notify_destroy(long id) {
    return mk_syscall6(MK_SYS_NOTIFY_DESTROY, id, 0, 0, 0, 0, 0);
}

long mk_shm_create(unsigned long size, unsigned int rights) {
    return mk_shm_create_flags(size, rights, 0);
}

long mk_shm_create_flags(unsigned long size, unsigned int rights,
                         unsigned int flags) {
    return mk_syscall6(MK_SYS_SHM_CREATE, (long)size, (long)rights,
                       (long)flags, 0, 0, 0);
}

long mk_shm_grant(int target_pid, long id, unsigned int rights) {
    return mk_syscall6(MK_SYS_SHM_GRANT, (long)target_pid, id,
                       (long)rights, 0, 0, 0);
}

long mk_shm_map(long id, unsigned long va, unsigned int prot) {
    return mk_syscall6(MK_SYS_SHM_MAP, id, (long)va, (long)prot,
                       0, 0, 0);
}

long mk_shm_unmap(long id, unsigned long va) {
    return mk_syscall6(MK_SYS_SHM_UNMAP, id, (long)va, 0, 0, 0, 0);
}

long mk_shm_revoke(long id) {
    return mk_syscall6(MK_SYS_SHM_REVOKE, id, 0, 0, 0, 0, 0);
}

long mk_shm_destroy(long id) {
    return mk_syscall6(MK_SYS_SHM_DESTROY, id, 0, 0, 0, 0, 0);
}

long mk_shm_phys(long id) {
    return mk_syscall6(MK_SYS_SHM_PHYS, id, 0, 0, 0, 0, 0);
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

long mk_monotonic_ms(void) {
    return mk_syscall6(MK_SYS_MONOTONIC_MS, 0, 0, 0, 0, 0, 0);
}

long mk_task_info(char *buf, unsigned long len) {
    return mk_syscall6(MK_SYS_TASK_INFO, (long)buf, (long)len, 0, 0, 0, 0);
}

long mk_spawn(const char *name) {
    return mk_syscall6(MK_SYS_SPAWN, (long)name, 0, 0, 0, 0, 0);
}

long mk_spawn_user(const char *name, long uid) {
    return mk_syscall6(MK_SYS_SPAWN_USER, (long)name, uid, 0, 0, 0, 0);
}

long mk_kill_sig(int pid, int sig) {
    return mk_syscall6(MK_SYS_KILL, pid, sig, 0, 0, 0, 0);
}

long mk_kill(int pid) {
    return mk_kill_sig(pid, 9);
}

long mk_sigtake(unsigned long mask) {
    return mk_syscall6(MK_SYS_SIGTAKE, (long)mask, 0, 0, 0, 0, 0);
}

long mk_exec_take(void) {
    return mk_syscall6(MK_SYS_EXEC_TAKE, 0, 0, 0, 0, 0, 0);
}

long mk_getcpu(void) {
    return mk_syscall6(MK_SYS_GETCPU, 0, 0, 0, 0, 0, 0);
}

long mk_cpu_count(void) {
    return mk_syscall6(MK_SYS_CPU_COUNT, 0, 0, 0, 0, 0, 0);
}

long mk_smp_debug(int which) {
    return mk_syscall6(MK_SYS_SMP_DEBUG, which, 0, 0, 0, 0, 0);
}

long mk_set_affinity(int pid, int cpu) {
    return mk_syscall6(MK_SYS_AFFINITY, pid, cpu, 0, 0, 0, 0);
}

long mk_phys(const void *va) {
    return mk_syscall6(MK_SYS_PHYS, (long)va, 0, 0, 0, 0, 0);
}

long mk_map_phys(unsigned long pa, unsigned long size) {
    return mk_syscall6(MK_SYS_MAP_PHYS, (long)pa, (long)size, 0, 0, 0, 0);
}

long mk_map_device(unsigned long pa, unsigned long size) {
    return mk_syscall6(MK_SYS_MAP_PHYS, (long)pa, (long)size, 1, 0, 0, 0);
}

long mk_map_noncache(unsigned long pa, unsigned long size) {
    return mk_syscall6(MK_SYS_MAP_PHYS, (long)pa, (long)size, 2, 0, 0, 0);
}

long mk_dma_alloc(unsigned long size, unsigned long align) {
    return mk_syscall6(MK_SYS_DMA_ALLOC, (long)size, (long)align, 0, 0, 0, 0);
}

long mk_unmap_phys(unsigned long va, unsigned long size) {
    return mk_syscall6(MK_SYS_UNMAP_PHYS, (long)va, (long)size, 0, 0, 0, 0);
}

long mk_cache_flush(unsigned long va, unsigned long size) {
    return mk_syscall6(MK_SYS_CACHE_FLUSH, (long)va, (long)size, 0, 0, 0, 0);
}

long mk_reboot(void) {
    return mk_syscall6(MK_SYS_REBOOT, 0, 0, 0, 0, 0, 0);
}

long mk_poweroff(void) {
    return mk_syscall6(MK_SYS_POWEROFF, 0, 0, 0, 0, 0, 0);
}

long mk_exec_image(const void *elf, unsigned long size, const char *name) {
    return mk_exec_image_args(elf, size, name, 0);
}

long mk_exec_image_begin(unsigned long max_size, const char *name) {
    return mk_syscall6(MK_SYS_EXEC_BEGIN, (long)max_size, (long)name, 0, 0,
                       0, 0);
}

long mk_exec_image_write(const void *data, unsigned long len) {
    return mk_syscall6(MK_SYS_EXEC_WRITE, (long)data, (long)len, 0, 0, 0, 0);
}

long mk_exec_image_commit(void) {
    return mk_syscall6(MK_SYS_EXEC_COMMIT, 0, 0, 0, 0, 0, 0);
}

long mk_exec_image_args(const void *elf, unsigned long size,
                        const char *name, char *const argv[]) {
    return mk_syscall6(MK_SYS_EXEC_IMAGE, (long)elf, (long)size,
                       (long)name, (long)argv, 0, 0);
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

static int reopen_service(const char *name) {
    for (int i = 0; i < 1000; i++) {
        oa_iface_t iface;
        memset(&iface, 0, sizeof(iface));
        int rc = oa_service_open(name, 1, 0, &iface);
        if (rc == 0) {
            return 0;
        }
        if (rc != -2 && rc != MK_EINVAL && rc != MK_EPIPE) {
            return rc;
        }
        mk_yield();
    }
    return -2;
}

static int reopen_console(void) {
    return reopen_service("console.v1");
}

static int reopen_clock(void) {
    return reopen_service("clock.v1");
}

static long console_write_ep(int ep, const char *text, unsigned long len) {
    int retried = 0;
    while (len > 0) {
        unsigned long chunk = len > MK_CHUNK ? MK_CHUNK : len;
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = MK_OP_CONSOLE_WRITE_ASYNC;
        mk_msg_set(&msg, text, chunk);
        long rc = mk_ipc_send(ep, &msg);
        if ((rc == MK_EINVAL || rc == MK_EPIPE) && !retried) {
            retried = 1;
            if (reopen_console() == 0 && g_console_ep > 0) {
                ep = g_console_ep;
                continue;
            }
        }
        if (rc < 0) {
            /* Console output is best-effort diagnostics; never block or
             * stall the caller on a full/slow console. */
            return 0;
        }
        text += chunk;
        len -= chunk;
    }
    return 0;
}

long mk_console_write_raw(const char *text, unsigned long len) {
    return console_write_ep(g_console_ep, text, len);
}

/* Fire-and-forget console output for services that must never block on the
 * console (for example the USB/block service, which the console itself may
 * need in order to flush its log file through VFS). */
long mk_console_write_async(const char *text, unsigned long len) {
    int ep = g_console_ep;
    while (len > 0) {
        unsigned long chunk = len > MK_CHUNK ? MK_CHUNK : len;
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = MK_OP_CONSOLE_WRITE_ASYNC;
        mk_msg_set(&msg, text, chunk);
        long rc = mk_ipc_send(ep, &msg);
        if (rc < 0) {
            return rc;
        }
        text += chunk;
        len -= chunk;
    }
    return 0;
}

long mk_console_write(const char *text, unsigned long len) {
    return mk_console_write_raw(text, len);
}

long mk_console_puts(const char *text) {
    return mk_console_write(text, mk_strlen(text));
}

static long console_readline_ep(int ep, char *buf, unsigned long max) {
    for (int attempt = 0; attempt < 2; attempt++) {
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = MK_OP_CONSOLE_READ;
        msg.words[0] = max;
        long rc = mk_ipc_call(ep, &msg);
        if ((rc == MK_EINVAL || rc == MK_EPIPE) && attempt == 0) {
            if (reopen_console() == 0 && g_console_ep > 0) {
                ep = g_console_ep;
                continue;
            }
        }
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
    return MK_EPIPE;
}

long mk_console_readline(char *buf, unsigned long max) {
    return console_readline_ep(g_console_ep, buf, max);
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

static long clock_rpc_ep(int ep, unsigned long op, unsigned long arg) {
    for (int attempt = 0; attempt < 2; attempt++) {
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = op;
        msg.words[0] = arg;
        long rc = mk_ipc_call(ep, &msg);
        if ((rc == MK_EINVAL || rc == MK_EPIPE) && attempt == 0) {
            if (reopen_clock() == 0 && g_clock_ep > 0) {
                ep = g_clock_ep;
                continue;
            }
        }
        if (rc < 0) {
            return rc;
        }
        return (long)msg.words[0];
    }
    return MK_EPIPE;
}

long mk_clock_rpc(unsigned long op, unsigned long arg) {
    return clock_rpc_ep(g_clock_ep, op, arg);
}

long mk_sleep_ticks(unsigned long ticks) {
    return mk_syscall6(MK_SYS_SLEEP_TICKS, (long)ticks, 0, 0, 0, 0, 0);
}

long mk_getpid(void) {
    return mk_syscall6(MK_SYS_GETPID, 0, 0, 0, 0, 0, 0);
}

long mk_getppid(void) {
    return mk_syscall6(MK_SYS_GETPPID, 0, 0, 0, 0, 0, 0);
}

long mk_getuid(void) {
    return mk_syscall6(MK_SYS_GETUID, 0, 0, 0, 0, 0, 0);
}

long mk_geteuid(void) {
    return mk_syscall6(MK_SYS_GETEUID, 0, 0, 0, 0, 0, 0);
}

long mk_setuid(long uid) {
    return mk_syscall6(MK_SYS_SETUID, uid, 0, 0, 0, 0, 0);
}

long mk_getgid(void) {
    return mk_syscall6(MK_SYS_GETGID, 0, 0, 0, 0, 0, 0);
}

long mk_getegid(void) {
    return mk_syscall6(MK_SYS_GETEGID, 0, 0, 0, 0, 0, 0);
}

long mk_gettid(void) {
    return mk_syscall6(MK_SYS_GETTID, 0, 0, 0, 0, 0, 0);
}

void mk_exit_group(int code) {
    mk_syscall6(MK_SYS_EXIT_GROUP, code, 0, 0, 0, 0, 0);
    for (;;) {
    }
}

long mk_mmap(long addr, long len, long prot, long flags, long fd, long off) {
    return mk_syscall6(MK_SYS_MMAP, addr, len, prot, flags, fd, off);
}

long mk_munmap(long addr, long len) {
    return mk_syscall6(MK_SYS_MUNMAP, addr, len, 0, 0, 0, 0);
}

long mk_mprotect(long addr, long len, long prot) {
    return mk_syscall6(MK_SYS_MPROTECT, addr, len, prot, 0, 0, 0);
}

long mk_brk(unsigned long addr) {
    return mk_syscall6(MK_SYS_BRK, (long)addr, 0, 0, 0, 0, 0);
}

long mk_fork(void) {
    return mk_syscall6(MK_SYS_FORK, 0, 0, 0, 0, 0, 0);
}

long mk_wait_raw(int pid, int *raw, int nohang) {
    return mk_syscall6(MK_SYS_WAITPID, pid, (long)raw, nohang, 0, 0, 0);
}

long mk_set_tls(unsigned long tls) {
    return mk_syscall6(MK_SYS_SET_TLS, (long)tls, 0, 0, 0, 0, 0);
}

long mk_get_tls(void) {
    return mk_syscall6(MK_SYS_GET_TLS, 0, 0, 0, 0, 0, 0);
}

long mk_exec_replace(const void *elf, unsigned long size,
                     char *const argv[], char *const envp[]) {
    return mk_syscall6(MK_SYS_EXECVE, (long)elf, (long)size,
                       (long)argv, (long)envp, 0, 0);
}

long mk_app_image(const char *name, void *buf, unsigned long len) {
    return mk_syscall6(MK_SYS_APP_IMAGE, (long)name, (long)buf,
                       (long)len, 0, 0, 0);
}

static long console_iface_write(void *ctx, const char *text,
                                unsigned long len) {
    return console_write_ep((int)(long)ctx, text, len);
}

static long console_iface_read_line(void *ctx, char *buf, unsigned long max) {
    return console_readline_ep((int)(long)ctx, buf, max);
}

const mk_console_ops_t console_ipc_ops = {
    .write = console_iface_write,
    .read_line = console_iface_read_line,
};

static long clock_iface_get(void *ctx) {
    return clock_rpc_ep((int)(long)ctx, MK_OP_CLOCK_GET, 0);
}

static long clock_iface_sleep(void *ctx, unsigned long ms) {
    return clock_rpc_ep((int)(long)ctx, MK_OP_CLOCK_SLEEP, ms);
}

const mk_clock_ops_t clock_ipc_ops = {
    .get = clock_iface_get,
    .sleep = clock_iface_sleep,
};

void mk_sleep(unsigned long ms) {
    if (ms == 0) {
        mk_yield();
        return;
    }
    unsigned long ticks = (ms * MK_TIMER_HZ + 999) / 1000;
    if (ticks == 0) {
        ticks = 1;
    }
    (void)mk_sleep_ticks(ticks);
}

/* ------------------------------------------------------------------------- */
