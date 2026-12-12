/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Minimal ARM64 microkernel for QEMU virt.
 *
 * Privileged code only owns tasks, address spaces, preemption and synchronous
 * IPC.  Console, clock and init are separate EL0 images embedded in the
 * firmware and started as user tasks.
 */

#include "kernel.h"
#include "microkernel.h"
#include "serial.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "aspace.h"
#include "loader.h"
#include "process.h"
#include "syscall.h"
#include "timer.h"

#define OA_USER_VA_LO 0x48000000UL
#define OA_USER_VA_HI 0x48600000UL
#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_TASKS 8
#define OA_MK_TIMER_HZ 100

extern char __kernel_end[];

extern const unsigned char oa_user_mk_console_elf[];
extern const unsigned long oa_user_mk_console_elf_size;
extern const unsigned char oa_user_mk_clock_elf[];
extern const unsigned long oa_user_mk_clock_elf_size;
extern const unsigned char oa_user_mk_init_elf[];
extern const unsigned long oa_user_mk_init_elf_size;
extern const unsigned char oa_user_mk_worker_elf[];
extern const unsigned long oa_user_mk_worker_elf_size;

void *memcpy(void *dst, const void *src, unsigned long n);

typedef struct {
    int used;
    int owner;
    int has_msg;
    int sender;
    unsigned long sender_va;
    mk_msg_t msg;
    int recv_wait;
    unsigned long recv_va;
    int reply_pending;
    int reply_to;
    unsigned long reply_va;
} mk_endpoint_t;

static mk_endpoint_t g_endpoints[MK_EP_MAX];
static unsigned long g_caps[OA_MK_TASKS];

static int user_range(unsigned long ptr, unsigned long len) {
    return ptr >= OA_USER_VA_LO && len <= OA_USER_VA_HI - ptr;
}

static int copy_from_user(void *dst, unsigned long src, unsigned long len) {
    if (!user_range(src, len)) {
        return MK_EINVAL;
    }
    memcpy(dst, (const void *)src, len);
    return 0;
}

static int copy_to_user(unsigned long dst, const void *src, unsigned long len) {
    if (!user_range(dst, len)) {
        return MK_EINVAL;
    }
    memcpy((void *)dst, src, len);
    return 0;
}

static int has_cap(int pid, unsigned long cap) {
    if (pid <= 0 || pid >= OA_MK_TASKS || !g_caps[pid]) {
        return 0;
    }
    return (g_caps[pid] & cap) != 0;
}

static void ipc_init(void) {
    for (int i = 0; i < MK_EP_MAX; i++) {
        g_endpoints[i].used = 0;
        g_endpoints[i].owner = 0;
        g_endpoints[i].has_msg = 0;
        g_endpoints[i].recv_wait = 0;
        g_endpoints[i].reply_pending = 0;
    }
    for (int i = 0; i < OA_MK_TASKS; i++) {
        g_caps[i] = 0;
    }
}

static int ipc_create(int ep, int owner) {
    if (ep <= 0 || ep >= MK_EP_MAX || owner <= 0) {
        return MK_EINVAL;
    }
    g_endpoints[ep].used = 1;
    g_endpoints[ep].owner = owner;
    return 0;
}

static void switch_to(int pid) {
    process_set_current(pid);
    aspace_switch(process_aspace(pid));
    syscall_set_switch_frame(process_frame(pid));
}

static long block_current(void) {
    int pid = process_current();
    if (pid <= 0) {
        return MK_EINVAL;
    }
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (frame) {
        frame[0] = 0; /* resume the syscall with success */
    }
    process_block(pid, 0);
    int next = process_next_runnable(pid);
    if (next <= 0) {
        serial_puts("[oa] microkernel: deadlock\n");
        cpu_halt();
    }
    switch_to(next);
    return 0;
}

static void *task_exit_current(int code) {
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    serial_puts("[oa] task exit pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" code=");
    serial_putu((unsigned long long)(unsigned int)code);
    serial_putc('\n');
    if (pid > 0) {
        g_caps[pid] = 0;
        process_exit(pid, code);
    }
    int next = pid > 0 ? process_next_runnable(pid) : 0;
    if (next <= 0) {
        serial_puts("[oa] microkernel: all clients done\n");
        cpu_halt();
    }
    process_set_current(next);
    aspace_switch(process_aspace(next));
    if (space) {
        aspace_destroy(space);
    }
    process_reap_orphans();
    return process_frame(next);
}

static long sys_debug_write(long ptr, long len, long a2, long a3, long a4,
                            long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!has_cap(pid, MK_CAP_DEBUG)) {
        return -1;
    }
    if (len < 0 || len > 4096 || !user_range((unsigned long)ptr,
                                             (unsigned long)len)) {
        return MK_EINVAL;
    }
    for (long i = 0; i < len; i++) {
        serial_putc(((const char *)ptr)[i]);
    }
    return len;
}

static long sys_ipc_call(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (ep <= 0 || ep >= MK_EP_MAX ||
        !has_cap(pid, MK_CAP_EP((int)ep))) {
        return -1;
    }
    mk_endpoint_t *endpoint = &g_endpoints[(int)ep];
    if (!endpoint->used) {
        return MK_EPIPE;
    }
    int owner = endpoint->owner;
    if (owner <= 0 ||
        (!process_is_runnable(owner) && !process_is_blocked(owner))) {
        return MK_EPIPE;
    }
    if (endpoint->has_msg) {
        return MK_EAGAIN;
    }

    mk_msg_t msg;
    if (copy_from_user(&msg, (unsigned long)msg_ptr, sizeof(msg)) != 0) {
        return MK_EINVAL;
    }
    msg.from = pid;
    msg.code = 0;
    endpoint->msg = msg;
    endpoint->has_msg = 1;
    endpoint->sender = pid;
    endpoint->sender_va = (unsigned long)msg_ptr;

    if (endpoint->recv_wait > 0) {
        int receiver = endpoint->recv_wait;
        unsigned long recv_va = endpoint->recv_va;
        oa_aspace_t current = aspace_current();
        if (aspace_switch(process_aspace(receiver)) == 0) {
            copy_to_user(recv_va, &endpoint->msg, sizeof(endpoint->msg));
            aspace_switch(current);
        }
        endpoint->recv_wait = 0;
        endpoint->has_msg = 0;
        endpoint->reply_pending = 1;
        endpoint->reply_to = pid;
        endpoint->reply_va = (unsigned long)msg_ptr;
        process_wake(receiver);
    }

    return block_current();
}

static long sys_ipc_recv(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (ep <= 0 || ep >= MK_EP_MAX ||
        !has_cap(pid, MK_CAP_EP((int)ep))) {
        return -1;
    }
    mk_endpoint_t *endpoint = &g_endpoints[(int)ep];
    if (!endpoint->used || endpoint->owner != pid) {
        return -1;
    }
    if (!user_range((unsigned long)msg_ptr, sizeof(mk_msg_t))) {
        return MK_EINVAL;
    }

    if (endpoint->has_msg) {
        copy_to_user((unsigned long)msg_ptr, &endpoint->msg, sizeof(mk_msg_t));
        endpoint->has_msg = 0;
        endpoint->reply_pending = 1;
        endpoint->reply_to = endpoint->sender;
        endpoint->reply_va = endpoint->sender_va;
        return 0;
    }

    endpoint->recv_wait = pid;
    endpoint->recv_va = (unsigned long)msg_ptr;
    return block_current();
}

static long sys_ipc_reply(long msg_ptr, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    for (int ep = 1; ep < MK_EP_MAX; ep++) {
        mk_endpoint_t *endpoint = &g_endpoints[ep];
        if (!endpoint->used || endpoint->owner != pid ||
            !endpoint->reply_pending) {
            continue;
        }
        mk_msg_t reply;
        if (copy_from_user(&reply, (unsigned long)msg_ptr, sizeof(reply)) != 0) {
            return MK_EINVAL;
        }
        int sender = endpoint->reply_to;
        unsigned long sender_va = endpoint->reply_va;
        oa_aspace_t current = aspace_current();
        if (sender > 0 && process_aspace(sender) &&
            aspace_switch(process_aspace(sender)) == 0) {
            copy_to_user(sender_va, &reply, sizeof(reply));
            aspace_switch(current);
        }
        endpoint->reply_pending = 0;
        process_wake(sender);
        return 0;
    }
    return -1;
}

static long sys_clock_get(long a0, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!has_cap(process_current(), MK_CAP_CLOCK)) {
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
    int next = process_next_runnable(pid);
    if (next > 0) {
        switch_to(next);
    }
    return 0;
}

static long sys_exit(long code, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *next = task_exit_current((int)code);
    syscall_set_switch_frame(next);
    return 0;
}

static void *svc_entry(void *frame) {
    int pid = process_current();
    if (pid > 0) {
        process_set_frame(pid, frame);
    }
    unsigned long *f = (unsigned long *)frame;
    long ret = syscall_dispatch((unsigned int)f[0],
                                (long)f[1],
                                (long)f[2],
                                (long)f[3],
                                (long)f[4],
                                (long)f[5],
                                (long)f[6]);
    f[0] = (unsigned long)ret;
    void *next = syscall_take_switch_frame();
    return next ? next : frame;
}

void *sync_entry(void *frame) {
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
    if (ec == 0x15) {
        return svc_entry(frame);
    }
    if (ec == 0x24 || ec == 0x25) {
        unsigned long far;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            return frame;
        }
    }
    int pid = process_current();
    serial_puts("[oa] fault pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" esr=");
    serial_putu((unsigned long long)esr);
    serial_putc('\n');
    return task_exit_current(-1);
}

void *irq_entry(void *frame) {
    unsigned int irq = intc_ack();
    if (irq < 1020) {
        irq_dispatch(irq);
        intc_eoi(irq);
    }
    int current = process_current();
    if (current > 0) {
        process_set_frame(current, frame);
    }
    int next = process_next_runnable(current);
    if (next > 0 && next != current) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        return process_frame(next);
    }
    return frame;
}

static int start_image(const unsigned char *elf, unsigned long size,
                       const char *name) {
    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[oa] microkernel: aspace_create failed\n");
        cpu_halt();
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[oa] microkernel: aspace_switch failed\n");
        cpu_halt();
    }
    oa_loaded_image_t image;
    if (loader_load(elf, size, &image) != 0) {
        serial_puts("[oa] microkernel: loader failed for ");
        serial_puts(name);
        serial_putc('\n');
        cpu_halt();
    }
    aspace_protect_code(space);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    int pid = process_create_user((void (*)(void *))image.entry,
                                  0,
                                  (void *)OA_USER_STACK_TOP,
                                  space);
    if (pid <= 0) {
        serial_puts("[oa] microkernel: process_create failed\n");
        cpu_halt();
    }
    serial_puts("[oa] microkernel: task ");
    serial_puts(name);
    serial_puts(" pid=");
    serial_putu((unsigned long long)pid);
    serial_putc('\n');
    return pid;
}

void kernel_main(const oa_boot_info_t *boot) {
    serial_init();
    serial_puts("[oa] microkernel: boot\n");

    if (exception_init() != 0 || irq_init() != 0) {
        serial_puts("[oa] microkernel: exception/irq init failed\n");
        cpu_halt();
    }

    unsigned long ram_end = 0x48000000UL;
    if (boot && boot->ram_size != 0) {
        ram_end = boot->ram_base + boot->ram_size;
    }
    if (pmm_init((unsigned long)__kernel_end, ram_end) != 0) {
        serial_puts("[oa] microkernel: pmm_init failed\n");
        cpu_halt();
    }
    if (mmu_init() != 0 || mmu_enable() != 0) {
        serial_puts("[oa] microkernel: mmu init failed\n");
        cpu_halt();
    }
    if (process_init() != 0) {
        serial_puts("[oa] microkernel: process_init failed\n");
        cpu_halt();
    }
    if (syscall_init() != 0) {
        serial_puts("[oa] microkernel: syscall_init failed\n");
        cpu_halt();
    }
    ipc_init();

    syscall_register(MK_SYS_DEBUG_WRITE, sys_debug_write);
    syscall_register(MK_SYS_IPC_RECV, sys_ipc_recv);
    syscall_register(MK_SYS_IPC_REPLY, sys_ipc_reply);
    syscall_register(MK_SYS_IPC_CALL, sys_ipc_call);
    syscall_register(MK_SYS_CLOCK_GET, sys_clock_get);
    syscall_register(MK_SYS_YIELD, sys_yield);
    syscall_register(MK_SYS_EXIT, sys_exit);
    syscall_register(60, sys_exit);

    int console_pid = start_image(oa_user_mk_console_elf,
                                  oa_user_mk_console_elf_size,
                                  "console");
    int clock_pid = start_image(oa_user_mk_clock_elf,
                                oa_user_mk_clock_elf_size,
                                "clock");
    int init_pid = start_image(oa_user_mk_init_elf,
                               oa_user_mk_init_elf_size,
                               "init");
    int worker_pid = start_image(oa_user_mk_worker_elf,
                                 oa_user_mk_worker_elf_size,
                                 "worker");

    ipc_create(MK_EP_CONSOLE, console_pid);
    ipc_create(MK_EP_CLOCK, clock_pid);
    g_caps[console_pid] = MK_CAP_DEBUG | MK_CAP_EP(MK_EP_CONSOLE);
    g_caps[clock_pid] = MK_CAP_CLOCK | MK_CAP_EP(MK_EP_CLOCK) |
                        MK_CAP_EP(MK_EP_CONSOLE);
    g_caps[init_pid] = MK_CAP_EP(MK_EP_CONSOLE) | MK_CAP_EP(MK_EP_CLOCK);
    g_caps[worker_pid] = MK_CAP_EP(MK_EP_CONSOLE);

    timer_init(OA_MK_TIMER_HZ);
    timer_start();
    if (timer_backend_init() != 0) {
        serial_puts("[oa] microkernel: timer backend failed\n");
        cpu_halt();
    }
    exception_set_dispatch(irq_entry);
    exception_irq_enable();
    serial_puts("[oa] microkernel: ipc ready, entering user mode\n");
    cpu_halt();
}
