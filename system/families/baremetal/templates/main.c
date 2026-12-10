/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "sched.h"
#include "timer.h"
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
#include "timer_arm_generic.h"

#define OA_TASKS 2
#define OA_STACK_SIZE 8192

extern char __kernel_end[];
extern const unsigned char oa_user_elf[];
extern const unsigned long oa_user_elf_size;

static unsigned char g_user_kstack[OA_TASKS][OA_STACK_SIZE] __attribute__((aligned(16)));
static oa_task_t g_tasks[OA_TASKS];
static unsigned long long g_user_tick[8];
static void *g_svc_frame;
static unsigned long g_mmap_next = 0x48600000UL;

static void on_tick(void *arg) {
    (void)arg;
}

static long sys_write(long ptr, long len, long a2, long a3, long a4, long a5) {
    (void)len;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    serial_puts((const char *)ptr);
    return 0;
}

static long sys_exit(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    int next = process_next_runnable(pid);
    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] exit\n");
    if (pid > 0 && pid <= OA_TASKS) {
        g_tasks[pid - 1].remaining = 0;
    }
    process_exit(pid, 0);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        g_svc_frame = process_frame(next);
        return 0;
    }
    serial_puts("[oa] all processes exited\n");
    cpu_halt();
}

static long sys_pid(long ptr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    unsigned long long tick = timer_ticks();
    if (pid > 0 && pid < 8 && g_user_tick[pid] != tick) {
        g_user_tick[pid] = tick;
        unsigned long magic = *(volatile unsigned long *)0x48400000UL;
        unsigned long mapped = ptr ? *(volatile unsigned long *)ptr : 0;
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

static long sys_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return process_current();
}

static long sys_mmap(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *page = pmm_alloc();
    if (!page) {
        return -1;
    }
    unsigned long va = g_mmap_next;
    g_mmap_next += 4096;
    if (aspace_map(aspace_current(), va, (unsigned long)page, 4096, 0) != 0) {
        pmm_free(page);
        return -1;
    }
    return (long)va;
}

static long sys_ticks(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)timer_ticks();
}

void *svc_entry(void *frame) {
    unsigned long *f = (unsigned long *)frame;
    g_svc_frame = 0;
    long ret = syscall_dispatch((unsigned int)f[0],
                                (long)f[1],
                                (long)f[2],
                                (long)f[3],
                                (long)f[4],
                                (long)f[5],
                                (long)f[6]);
    f[0] = (unsigned long)ret;
    return g_svc_frame ? g_svc_frame : frame;
}

void *irq_entry(void *frame) {
    unsigned int irq = intc_ack();
    if (irq >= 1020) {
        return frame;
    }

    irq_dispatch(irq);
    intc_eoi(irq);

    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }

    int cur_task = cur > 0 ? cur - 1 : -1;
    sched_on_tick((int)timer_ticks(), cur_task);
    int next = sched_pick_next((int)timer_ticks(), cur_task);
    if (next >= 0) {
        int pid = next + 1;
        process_set_current(pid);
        aspace_switch(process_aspace(pid));
        return process_frame(pid);
    }
    return frame;
}

void kernel_main(void) {
    serial_init();
    serial_puts("[oa] arm64 virt kernel\n");

    if (exception_init() != 0) {
        serial_puts("[oa] exception_init failed\n");
        cpu_halt();
    }
    if (irq_init() != 0) {
        serial_puts("[oa] irq_init failed\n");
        cpu_halt();
    }

    if (pmm_init((unsigned long)__kernel_end, 0x48000000UL) != 0) {
        serial_puts("[oa] pmm_init failed\n");
        cpu_halt();
    }
    void *p0 = pmm_alloc();
    void *p1 = pmm_alloc();
    void *p2 = pmm_alloc();
    if (!p0 || !p1 || !p2) {
        serial_puts("[oa] pmm_alloc failed\n");
        cpu_halt();
    }
    *(volatile unsigned long *)p0 = 0x1122334455667788UL;
    *(volatile unsigned long *)p1 = 0x8877665544332211UL;
    if (*(volatile unsigned long *)p0 != 0x1122334455667788UL ||
        *(volatile unsigned long *)p1 != 0x8877665544332211UL) {
        serial_puts("[oa] pmm readback failed\n");
        cpu_halt();
    }
    pmm_free(p2);
    serial_puts("[oa] pmm ok, free pages=");
    serial_putu(pmm_free_count());
    serial_putc('\n');

    if (mmu_init() != 0 || mmu_enable() != 0) {
        serial_puts("[oa] mmu init failed\n");
        cpu_halt();
    }
    serial_puts("[oa] mmu ok, translate=");
    serial_putu(mmu_translate((unsigned long)p0));
    serial_putc('\n');

    oa_loaded_image_t image;
    if (loader_load(oa_user_elf, oa_user_elf_size, &image) != 0) {
        serial_puts("[oa] loader_load failed\n");
        cpu_halt();
    }
    serial_puts("[oa] ELF entry=");
    serial_putu(image.entry);
    serial_puts(", segments=");
    serial_putu((unsigned long long)image.segments);
    serial_putc('\n');

    if (process_init() != 0) {
        serial_puts("[oa] process_init failed\n");
        cpu_halt();
    }
    for (int i = 0; i < OA_TASKS; i++) {
        g_tasks[i].id = i;
        g_tasks[i].arrival = 0;
        g_tasks[i].work = 1;
        g_tasks[i].remaining = 1000000;
        g_tasks[i].started = 0;
        g_tasks[i].first_run = 0;
        g_tasks[i].completion = 0;

        oa_aspace_t space = aspace_create();
        if (!space) {
            serial_puts("[oa] aspace_create failed\n");
            cpu_halt();
        }
        void *user_top = (void *)(0x48300000UL + (unsigned long)i * 0x80000UL);
        int pid = process_create((void (*)(void *))image.entry,
                                 0,
                                 user_top,
                                 g_user_kstack[i],
                                 sizeof(g_user_kstack[i]));
        if (pid < 0) {
            serial_puts("[oa] process_create failed\n");
            cpu_halt();
        }
        process_set_aspace(pid, space);
        aspace_switch(space);
        *(volatile unsigned long *)0x48400000UL = 0x5000UL + (unsigned long)pid;
    }
    aspace_switch(process_aspace(1));
    serial_puts("[oa] processes=");
    serial_putu((unsigned long long)process_count());
    serial_putc('\n');

    if (syscall_init() != 0) {
        serial_puts("[oa] syscall_init failed\n");
        cpu_halt();
    }
    syscall_register(0, sys_write);
    syscall_register(1, sys_exit);
    syscall_register(2, sys_pid);
    syscall_register(4, sys_mmap);
    syscall_register(5, sys_getpid);
    syscall_register(6, sys_ticks);

    sched_init(g_tasks, OA_TASKS);
    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();

    if (timer_arm_generic_init() != 0) {
        serial_puts("[oa] timer_arm_generic_init failed\n");
        cpu_halt();
    }

    exception_set_dispatch(irq_entry);
    serial_puts("[oa] timer IRQ 4 Hz, scheduling user processes\n");
    exception_irq_enable();

    cpu_halt();
}
