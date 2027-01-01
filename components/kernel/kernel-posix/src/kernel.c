/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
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
#include "context.h"
#include "syscall.h"
#include "posix.h"
#include "vfs.h"
#include "block.h"
#include "usercopy.h"
#include "kernel.h"
#include "smp.h"
#include "runtime_kernel.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_KERNEL_CPUS 4
#define OA_KERNEL_START_CPUS 2
#define OA_KERNEL_TIMER_HZ 4
#define OA_KERNEL_IPI 0

extern char vector_table[];

extern char __kernel_end[];
extern const unsigned char oa_init_elf[];
extern const unsigned long oa_init_elf_size;

static unsigned char g_block_sector[512] __attribute__((aligned(16)));
static oa_aspace_t g_idle_space;
static volatile int g_smp_sched;
static volatile unsigned long g_smp_user_sched;

static void block_selftest(void) {
    int dev = block_open(0);
    if (dev < 0) {
        serial_puts("[oa] block init failed\n");
        return;
    }
    serial_puts("[oa] block capacity=");
    serial_putu(block_capacity(dev));
    serial_putc('\n');

    if (block_read(dev, 1000, 1, g_block_sector) != 0) {
        serial_puts("[oa] block read failed\n");
        return;
    }
    unsigned long long *words = (unsigned long long *)g_block_sector;
    const unsigned long long tag = 0x4f412d424c4b3031ULL;
    if (words[0] == tag) {
        words[1]++;
    } else {
        words[0] = tag;
        words[1] = 1;
    }
    if (block_write(dev, 1000, 1, g_block_sector) != 0) {
        serial_puts("[oa] block write failed\n");
        return;
    }
    if (block_read(dev, 1000, 1, g_block_sector) != 0) {
        serial_puts("[oa] block reread failed\n");
        return;
    }
    serial_puts("[oa] block counter=");
    serial_putu(words[1]);
    serial_putc('\n');
}

static void on_tick(void *arg) {
    (void)arg;
}

void *svc_entry(void *frame) {
    smp_lock();
    int pid = process_current();
    if (pid > 0) {
        process_set_frame(pid, frame);
    }
    unsigned long nr = 0;
    unsigned long a0 = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0;
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_NR, &nr);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG0, &a0);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG1, &a1);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG2, &a2);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG3, &a3);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG4, &a4);
    context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG5, &a5);
    syscall_take_switch_frame();
    long ret = syscall_dispatch((unsigned int)nr,
                                (long)a0,
                                (long)a1,
                                (long)a2,
                                (long)a3,
                                (long)a4,
                                (long)a5);
    if (!posix_take_exec_pending()) {
        context_frame_set(frame, OA_CONTEXT_REG_RETURN, (unsigned long)ret);
    }
    void *next = syscall_take_switch_frame();
    if (!next) {
        posix_deliver_signal((unsigned long *)frame);
    }
    smp_unlock();
    return next ? next : frame;
}

void *sync_entry(void *frame) {
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
    if (ec == 0x15) {
        return svc_entry(frame);
    }
    smp_lock();
    if (ec == 0x24 || ec == 0x25) {
        unsigned long far = 0;
#if defined(__aarch64__) && !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
#endif
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            smp_unlock();
            return frame;
        }
    }

    int pid = process_current();
    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] fault\n");
    oa_aspace_t old_space = process_aspace(pid);
    posix_process_cleanup(pid);
    process_exit(pid, -1);

    int next = posix_pick_next(pid);
    if (next > 0) {
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            if (old_space) {
                aspace_destroy(old_space);
            }
            process_reap_orphans();
            posix_deliver_signal((unsigned long *)next_frame);
            smp_unlock();
            return next_frame;
        }
    }
    int others = process_count();
    oa_process_info_t info;
    if (process_info(pid, &info) == 0) {
        others--;
    }
    if (others == 0) {
        serial_puts("[oa] all processes exited\n");
    }
    posix_idle_release(old_space);
}

static void *smp_schedule_cpu1(void *frame) {
    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }
    int next = posix_pick_next(cur);
    if (next > 0) {
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            posix_deliver_signal((unsigned long *)next_frame);
            if (!g_smp_user_sched) {
                g_smp_user_sched = 1;
                serial_puts("[oa] smp user cpu1\n");
            }
            return next_frame;
        }
    }
    if (cur > 0) {
        posix_idle_release(0);
    }
    return frame;
}

void *irq_entry(void *frame) {
    smp_lock();
    if (cpu_id() != 0) {
        unsigned int irq = intc_ack();
        if (irq < 1020) {
            smp_handle_irq(irq);
            intc_eoi(irq);
        }
        if (!g_smp_sched) {
            smp_unlock();
            return frame;
        }
        void *next_frame = smp_schedule_cpu1(frame);
        smp_unlock();
        return next_frame;
    }

    unsigned int irq = intc_ack();
    if (irq >= 1020) {
        smp_unlock();
        return frame;
    }

    irq_dispatch(irq);
    intc_eoi(irq);

    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }

    int next = posix_pick_next(cur);
    if (next > 0) {
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            if (!g_smp_sched) {
                g_smp_sched = 1;
            }
            posix_deliver_signal((unsigned long *)next_frame);
            smp_unlock();
            return next_frame;
        }
    }
    posix_deliver_signal((unsigned long *)frame);
    if (cur > 0 && !process_is_available(cur)) {
        posix_idle_release(0);
    }
    smp_unlock();
    return frame;
}

static oa_runtime_t g_kernel_runtime;
static oa_runtime_table_t g_kernel_runtime_caps;

void kernel_main(const oa_boot_info_t *boot) {
    serial_init();
    serial_puts("[oa] kernel-posix\n");

    if (exception_init() != 0) {
        serial_puts("[oa] exception_init failed\n");
        cpu_halt();
    }
    if (irq_init() != 0) {
        serial_puts("[oa] irq_init failed\n");
        cpu_halt();
    }

    if (pmm_init_map(&boot->memmap) != 0) {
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
    *(volatile unsigned long long *)p0 = 0x1122334455667788ULL;
    *(volatile unsigned long long *)p1 = 0x8877665544332211ULL;
    if (*(volatile unsigned long long *)p0 != 0x1122334455667788ULL ||
        *(volatile unsigned long long *)p1 != 0x8877665544332211ULL) {
        serial_puts("[oa] pmm readback failed\n");
        cpu_halt();
    }
    pmm_free(p2);
    serial_puts("[oa] pmm ok, free pages=");
    serial_putu(pmm_free_count());
    serial_putc('\n');

    if (mmu_init(&boot->mmu_map) != 0 || mmu_enable() != 0) {
        serial_puts("[oa] mmu init failed\n");
        cpu_halt();
    }
    serial_puts("[oa] mmu ok, translate=");
    serial_putu(mmu_translate((unsigned long)p0));
    serial_putc('\n');

    block_selftest();

    if (process_init() != 0) {
        serial_puts("[oa] process_init failed\n");
        cpu_halt();
    }
    serial_puts("[oa] context ok capacity=");
    serial_putu(context_capacity());
    serial_puts(" caps=0x");
    serial_puthex(context_caps());
    serial_putc('\n');
    g_idle_space = aspace_create();
    if (!g_idle_space) {
        serial_puts("[oa] idle aspace failed\n");
        cpu_halt();
    }
    posix_set_idle_space(g_idle_space);
    sched_reset_pid();

    oa_aspace_t space = aspace_create();
    if (!space) {
        serial_puts("[oa] aspace_create failed\n");
        cpu_halt();
    }
    if (aspace_switch(space) != 0) {
        serial_puts("[oa] aspace_switch failed\n");
        cpu_halt();
    }
    oa_loaded_image_t image;
    if (loader_load(oa_init_elf, oa_init_elf_size, &image) != 0) {
        serial_puts("[oa] loader_load failed\n");
        cpu_halt();
    }
    aspace_protect_code(space);
#if defined(__aarch64__) && !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
#endif
    serial_puts("[oa] ELF entry=");
    serial_putu(image.entry);
    serial_puts(", segments=");
    serial_putu((unsigned long long)image.segments);
    serial_putc('\n');

    int pid = process_create_user((void (*)(void *))image.entry,
                                  0,
                                  (void *)OA_USER_STACK_TOP,
                                  space);
    if (pid < 0) {
        serial_puts("[oa] process_create failed\n");
        cpu_halt();
    }
    process_set_name((oa_pid_t)pid, "init");
    aspace_switch(process_aspace(pid));
    *(volatile unsigned long *)0x48400000UL = 0x5000UL + (unsigned long)pid;
    serial_puts("[oa] processes=");
    serial_putu((unsigned long long)process_count());
    serial_putc('\n');

    if (runtime_kernel_init(&g_kernel_runtime, &g_kernel_runtime_caps) != OA_OK) {
        serial_puts("[oa] runtime_kernel_init failed\n");
        cpu_halt();
    }

    if (syscall_init() != 0) {
        serial_puts("[oa] syscall_init failed\n");
        cpu_halt();
    }
    if (posix_init() != 0) {
        serial_puts("[oa] posix_init failed\n");
        cpu_halt();
    }

    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();

    if (timer_backend_init() != 0) {
        serial_puts("[oa] timer_arm_generic_init failed\n");
        cpu_halt();
    }

    exception_set_dispatch(irq_entry);
    if (smp_init(OA_KERNEL_CPUS, OA_KERNEL_START_CPUS, vector_table,
                 OA_KERNEL_TIMER_HZ, OA_KERNEL_IPI, 0, "[oa] smp", 0) != 0) {
        serial_puts("[oa] smp init failed\n");
        cpu_halt();
    }
    smp_start();
    smp_selftest(SMP_SELFTEST_ALL);
    serial_puts("[oa] timer IRQ 4 Hz, scheduling user processes\n");
    exception_irq_enable();

    cpu_halt();
}
