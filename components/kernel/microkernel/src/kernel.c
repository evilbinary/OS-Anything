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
#include "syscall_mk.h"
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
    return mk_exit_current(-1);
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

int task_spawn_image(const char *name) {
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

    if (mk_syscall_init(console_pid, clock_pid) != 0) {
        serial_puts("[oa] microkernel: syscall-mk init failed\n");
        cpu_halt();
    }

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
