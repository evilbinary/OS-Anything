/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Replaceable microkernel syscall ABI.  The kernel keeps only privileged
 * image loading; this component owns the user-visible syscall table.
 */

#include "mk_syscall.h"
#include "aspace.h"
#include "cpu.h"
#include "exception.h"
#include "ipc.h"
#include "process.h"
#include "serial.h"
#include "string.h"
#include "syscall.h"
#include "timer.h"
#include "usercopy.h"

extern int task_spawn_image(const char *name);
extern int task_spawn_elf(const unsigned char *elf, unsigned long size,
                          const char *name);
extern int task_kill(int pid);
extern void oa_kernel_idle(void) __attribute__((noreturn));
extern void oa_kernel_idle_release(oa_aspace_t old_space)
    __attribute__((noreturn));
extern void oa_kernel_event_rearm(int pid, unsigned long mask);
extern int oa_kernel_pick_next(int current);

static int g_clock_pid;
static int g_console_pid;
static int g_service_pid;

void *mk_exit_current(int code) {
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    serial_puts("[oa] task exit pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" code=");
    serial_putu((unsigned long long)(unsigned int)code);
    serial_putc('\n');
    if (pid > 0) {
        ipc_release(pid);
        process_exit(pid, code);
    }
    int next = pid > 0 ? oa_kernel_pick_next(pid) : 0;
    if (next <= 0) {
        int others = process_count();
        oa_process_info_t info;
        if (pid > 0 && process_info(pid, &info) == 0) {
            others--;
        }
        if (others <= 0) {
            serial_puts("[oa] microkernel: all clients done\n");
        }
        oa_kernel_idle_release(space);
    }
    process_set_current(next);
    aspace_switch(process_aspace(next));
    if (space) {
        aspace_destroy(space);
    }
    process_reap_orphans();
    return process_frame(next);
}

static int append_str(char *buf, int pos, int max, const char *text) {
    while (*text && pos < max) {
        buf[pos++] = *text++;
    }
    return pos;
}

static int append_num(char *buf, int pos, int max, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos < max) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

static const char *process_state_name(int state) {
    if (state == 1) {
        return "runnable";
    }
    if (state == 2) {
        return "blocked";
    }
    if (state == 3) {
        return "dead";
    }
    return "unknown";
}

static long sys_task_info(long ptr, long len, long a2, long a3, long a4,
                          long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (len <= 0 || len > 512 ||
        !user_range_ok((const void *)ptr, (unsigned long)len)) {
        return -22;
    }
    char out[256];
    int pos = 0;
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_process_info_t info;
        if (process_info(pid, &info) != 0) {
            continue;
        }
        pos = append_str(out, pos, (int)sizeof(out), "pid=");
        pos = append_num(out, pos, (int)sizeof(out), (unsigned long)pid);
        pos = append_str(out, pos, (int)sizeof(out), " name=");
        pos = append_str(out, pos, (int)sizeof(out),
                         info.name[0] ? info.name : "?");
        pos = append_str(out, pos, (int)sizeof(out), " state=");
        pos = append_str(out, pos, (int)sizeof(out),
                         process_state_name(info.state));
        pos = append_str(out, pos, (int)sizeof(out), " cpu=");
        int cpu = info.cpu >= 0 ? info.cpu : process_affinity(pid);
        if (cpu < 0) {
            cpu = 0;
        }
        pos = append_num(out, pos, (int)sizeof(out), (unsigned long)cpu);
        pos = append_str(out, pos, (int)sizeof(out), "\n");
    }
    if (pos > len) {
        pos = (int)len;
    }
    if (copy_to_user((void *)ptr, out, (unsigned long)pos) != 0) {
        return -22;
    }
    return pos;
}

static long sys_ipc_call(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_call(ep, msg_ptr);
}

static long sys_ipc_recv(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_recv(ep, msg_ptr);
}

static long sys_ipc_try_recv(long ep, long msg_ptr, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_try_recv(ep, msg_ptr);
}

static long sys_ipc_reply(long msg_ptr, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_reply(msg_ptr);
}

static long sys_wait(long mask, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || mask == 0) {
        return -22;
    }
    unsigned long events = process_take_events(pid, (unsigned long)mask);
    if (events != 0) {
        return (long)events;
    }
    if (pid == g_console_pid && ((unsigned long)mask & MK_EVENT_UART) != 0) {
        oa_kernel_event_rearm(pid, (unsigned long)mask);
    }
    process_set_wait_mask(pid, (unsigned long)mask);
    process_block(pid, 0);
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        syscall_set_switch_frame(process_frame(next));
        return 0;
    }
    oa_kernel_idle();
}

static long sys_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)cpu_id();
}

static long sys_phys(long va, long a1, long a2, long a3, long a4,
                     long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!user_range_ok((const void *)va, 1)) {
        return -22;
    }
    unsigned long pa = aspace_translate(aspace_current(), (unsigned long)va);
    return pa ? (long)pa : -22;
}

#define MK_EXEC_MAX (256UL * 1024UL)
static unsigned char g_exec_image[MK_EXEC_MAX] __attribute__((aligned(16)));

static long sys_exec_image(long elf, long size, long name_ptr, long a3,
                           long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (size <= 0 || (unsigned long)size > MK_EXEC_MAX ||
        !user_range_ok((const void *)elf, (unsigned long)size) ||
        !user_range_ok((const void *)name_ptr, 1)) {
        return -22;
    }
    char name[16];
    if (copy_from_user(name, (const void *)name_ptr, sizeof(name) - 1) != 0) {
        return -22;
    }
    name[sizeof(name) - 1] = 0;
    if (copy_from_user(g_exec_image, (const void *)elf,
                       (unsigned long)size) != 0) {
        return -22;
    }
    return task_spawn_elf(g_exec_image, (unsigned long)size, name);
}

static long sys_clock_get(long a0, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != g_clock_pid) {
        return -1;
    }
    return (long)timer_ticks();
}

static long sys_yield(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        syscall_set_switch_frame(process_frame(next));
    }
    return 0;
}

static long sys_exit(long code, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *next = mk_exit_current((int)code);
    syscall_set_switch_frame(next);
    return 0;
}

static long sys_cap_grant(long target, long ep, long rights, long a3,
                          long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != g_service_pid) {
        return -1;
    }
    if (target <= 0 || ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    unsigned int value = rights ? (unsigned int)rights : 0xFFFFFFFFu;
    return ipc_grant_rights((int)target, (unsigned int)ep, value);
}

static long sys_cap_revoke(long target, long ep, long a2, long a3, long a4,
                           long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != g_service_pid) {
        return -1;
    }
    if (target <= 0 || ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_revoke((int)target, (unsigned int)ep);
}

static long sys_cap_revoke_ep(long ep, long a1, long a2, long a3, long a4,
                              long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != g_service_pid) {
        return -1;
    }
    if (ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_revoke_endpoint((unsigned int)ep);
}

static long sys_cap_derive(long parent, long rights, long a2, long a3,
                           long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (parent <= 0 || rights <= 0) {
        return -22;
    }
    return ipc_derive_rights(process_current(), (unsigned int)parent,
                             (unsigned int)rights);
}

static long sys_cap_revoke_token(long token, long a1, long a2, long a3,
                                 long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (token <= 0) {
        return -22;
    }
    return ipc_revoke_token(process_current(), (unsigned int)token);
}

static long sys_ep_owner(long ep, long a1, long a2, long a3, long a4,
                         long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != g_service_pid) {
        return -1;
    }
    if (ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_endpoint_owner((unsigned int)ep);
}

static long sys_spawn(long name_ptr, long a1, long a2, long a3, long a4,
                      long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char name[16];
    if (!user_range_ok((const void *)name_ptr, 1) ||
        copy_from_user(name, (const void *)name_ptr, sizeof(name) - 1) != 0) {
        return -22;
    }
    name[sizeof(name) - 1] = 0;
    return task_spawn_image(name);
}

static long sys_kill(long pid, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return task_kill((int)pid);
}

void mk_syscall_set_service(int service_pid) {
    g_service_pid = service_pid;
}

int mk_syscall_init(int console_pid, int clock_pid) {
    g_console_pid = console_pid;
    g_clock_pid = clock_pid;
    if (syscall_register(MK_SYS_IPC_RECV, sys_ipc_recv) != 0 ||
        syscall_register(MK_SYS_IPC_TRY_RECV, sys_ipc_try_recv) != 0 ||
        syscall_register(MK_SYS_IPC_REPLY, sys_ipc_reply) != 0 ||
        syscall_register(MK_SYS_IPC_CALL, sys_ipc_call) != 0 ||
        syscall_register(MK_SYS_CLOCK_GET, sys_clock_get) != 0 ||
        syscall_register(MK_SYS_TASK_INFO, sys_task_info) != 0 ||
        syscall_register(MK_SYS_SPAWN, sys_spawn) != 0 ||
        syscall_register(MK_SYS_WAIT, sys_wait) != 0 ||
        syscall_register(MK_SYS_GETCPU, sys_getcpu) != 0 ||
        syscall_register(MK_SYS_PHYS, sys_phys) != 0 ||
        syscall_register(MK_SYS_EXEC_IMAGE, sys_exec_image) != 0 ||
        syscall_register(MK_SYS_KILL, sys_kill) != 0 ||
        syscall_register(MK_SYS_CAP_GRANT, sys_cap_grant) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE, sys_cap_revoke) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE_EP, sys_cap_revoke_ep) != 0 ||
        syscall_register(MK_SYS_CAP_DERIVE, sys_cap_derive) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE_TOKEN, sys_cap_revoke_token) != 0 ||
        syscall_register(MK_SYS_EP_OWNER, sys_ep_owner) != 0 ||
        syscall_register(MK_SYS_YIELD, sys_yield) != 0 ||
        syscall_register(MK_SYS_EXIT, sys_exit) != 0 ||
        syscall_register(60, sys_exit) != 0) {
        return -1;
    }
    return 0;
}
