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
#include "ipc.h"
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
#include "string.h"
#include "syscall.h"
#include "timer.h"
#include "usercopy.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_TIMER_HZ 100
#define OA_MK_UART_IRQ 33

extern char __kernel_end[];

extern const unsigned char oa_user_mk_console_elf[];
extern const unsigned long oa_user_mk_console_elf_size;
extern const unsigned char oa_user_mk_clock_elf[];
extern const unsigned long oa_user_mk_clock_elf_size;
extern const unsigned char oa_user_mk_init_elf[];
extern const unsigned long oa_user_mk_init_elf_size;
extern const unsigned char oa_user_mk_worker_elf[];
extern const unsigned long oa_user_mk_worker_elf_size;
extern const unsigned char oa_user_mk_shell_elf[];
extern const unsigned long oa_user_mk_shell_elf_size;
extern const unsigned char oa_user_mk_hello_elf[];
extern const unsigned long oa_user_mk_hello_elf_size;

typedef struct {
    const char *name;
    const unsigned char *elf;
    const unsigned long *size;
} mk_image_t;

static const mk_image_t g_images[] = {
    {"console", oa_user_mk_console_elf, &oa_user_mk_console_elf_size},
    {"clock", oa_user_mk_clock_elf, &oa_user_mk_clock_elf_size},
    {"init", oa_user_mk_init_elf, &oa_user_mk_init_elf_size},
    {"worker", oa_user_mk_worker_elf, &oa_user_mk_worker_elf_size},
    {"shell", oa_user_mk_shell_elf, &oa_user_mk_shell_elf_size},
    {"hello", oa_user_mk_hello_elf, &oa_user_mk_hello_elf_size},
};

static int g_console_pid;
static int g_clock_pid;

static void uart_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    if (g_console_pid > 0) {
        process_raise_event(g_console_pid, MK_EVENT_UART);
    }
}

static const mk_image_t *find_image(const char *name) {
    for (unsigned long i = 0; i < sizeof(g_images) / sizeof(g_images[0]); i++) {
        if (strcmp(g_images[i].name, name) == 0) {
            return &g_images[i];
        }
    }
    return 0;
}

static void switch_to(int pid) {
    process_set_current(pid);
    aspace_switch(process_aspace(pid));
    syscall_set_switch_frame(process_frame(pid));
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
        ipc_release(pid);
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
    process_set_wait_mask(pid, (unsigned long)mask);
    process_block(pid, 0);
    int next = process_next_runnable(pid);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        syscall_set_switch_frame(process_frame(next));
        return 0;
    }
    /* No idle task yet: return to the caller and retry after an IRQ. */
    process_wake(pid);
    return 0;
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
                       const char *name, unsigned long device_pa) {
    oa_aspace_t previous = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[oa] microkernel: aspace_create failed\n");
        cpu_halt();
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[oa] microkernel: aspace_switch failed\n");
        cpu_halt();
    }
    if (device_pa &&
        aspace_map_device(space, 0x48600000UL, device_pa, 4096) != 0) {
        serial_puts("[oa] microkernel: device map failed\n");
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
    if (previous) {
        aspace_switch(previous);
    }
    int pid = process_create_user((void (*)(void *))image.entry,
                                  0,
                                  (void *)OA_USER_STACK_TOP,
                                  space);
    if (pid <= 0) {
        serial_puts("[oa] microkernel: process_create failed\n");
        cpu_halt();
    }
    process_set_name(pid, name);
    serial_puts("[oa] microkernel: task ");
    serial_puts(name);
    serial_puts(" pid=");
    serial_putu((unsigned long long)pid);
    serial_putc('\n');
    return pid;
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
    const mk_image_t *image = find_image(name);
    if (!image) {
        return -22;
    }
    if (strcmp(name, "hello") != 0 && strcmp(name, "worker") != 0) {
        return -1;
    }
    int pid = start_image(image->elf, *image->size, image->name, 0);
    if (pid > 0) {
        process_set_parent(pid, 0);
        ipc_grant(pid, MK_EP_CONSOLE);
    }
    return pid;
}

void kernel_main(const oa_boot_info_t *boot) {
    serial_init();
    serial_puts("[oa] microkernel: boot\n");

    if (exception_init() != 0 || irq_init() != 0) {
        serial_puts("[oa] microkernel: exception/irq init failed\n");
        cpu_halt();
    }

    if (pmm_init_map(&boot->memmap) != 0) {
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

    syscall_register(MK_SYS_IPC_RECV, sys_ipc_recv);
    syscall_register(MK_SYS_IPC_TRY_RECV, sys_ipc_try_recv);
    syscall_register(MK_SYS_IPC_REPLY, sys_ipc_reply);
    syscall_register(MK_SYS_IPC_CALL, sys_ipc_call);
    syscall_register(MK_SYS_CLOCK_GET, sys_clock_get);
    syscall_register(MK_SYS_TASK_INFO, sys_task_info);
    syscall_register(MK_SYS_SPAWN, sys_spawn);
    syscall_register(MK_SYS_WAIT, sys_wait);
    syscall_register(MK_SYS_YIELD, sys_yield);
    syscall_register(MK_SYS_EXIT, sys_exit);
    syscall_register(60, sys_exit);

    int console_pid = start_image(oa_user_mk_console_elf,
                                  oa_user_mk_console_elf_size,
                                  "console", 0x09000000UL);
    int clock_pid = start_image(oa_user_mk_clock_elf,
                                oa_user_mk_clock_elf_size,
                                "clock", 0);
    int init_pid = start_image(oa_user_mk_init_elf,
                               oa_user_mk_init_elf_size,
                               "init", 0);
    int worker_pid = start_image(oa_user_mk_worker_elf,
                                 oa_user_mk_worker_elf_size,
                                 "worker", 0);
    int shell_pid = start_image(oa_user_mk_shell_elf,
                                oa_user_mk_shell_elf_size,
                                "shell", 0);

    ipc_create(MK_EP_CONSOLE, console_pid);
    ipc_create(MK_EP_CLOCK, clock_pid);
    ipc_create(MK_EP_SHELL, shell_pid);
    ipc_grant(console_pid, MK_EP_CONSOLE);
    ipc_grant(clock_pid, MK_EP_CLOCK);
    ipc_grant(clock_pid, MK_EP_CONSOLE);
    ipc_grant(init_pid, MK_EP_CONSOLE);
    ipc_grant(init_pid, MK_EP_CLOCK);
    ipc_grant(init_pid, MK_EP_SHELL);
    ipc_grant(worker_pid, MK_EP_CONSOLE);
    ipc_grant(shell_pid, MK_EP_CONSOLE);
    ipc_grant(shell_pid, MK_EP_CLOCK);
    ipc_grant(shell_pid, MK_EP_SHELL);
    g_console_pid = console_pid;
    g_clock_pid = clock_pid;

    if (irq_register(OA_MK_UART_IRQ, uart_irq, 0) != 0 ||
        irq_enable(OA_MK_UART_IRQ) != 0) {
        serial_puts("[oa] microkernel: uart irq setup failed\n");
        cpu_halt();
    }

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
