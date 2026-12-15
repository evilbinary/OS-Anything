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
#include "irq.h"
#include "cap.h"
#include "notify.h"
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
#include "mk_syscall.h"
#include "runtime_kernel.h"
#include "timer.h"
#include "usercopy.h"
#include "smp.h"
#include "sched.h"
#include "sched.h"
#include "vm.h"
#include "oa_kernel_device_config.generated.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_TIMER_HZ 100
#define OA_MK_CPUS 4
#define OA_MK_START_CPUS 2
#define OA_MK_IPI 1
#define OA_MK_IPI_TLB 2
#define OA_MK_UART_IRQ_DEFAULT 33
#define OA_SCHED_PIDS 64
#define OA_MK_PAGING_FRAMES 1024

extern char __kernel_end[];
extern int oa_board_init(void) __attribute__((weak));
extern void shm_release(int pid);

extern const unsigned char oa_user_console_elf[];
extern const unsigned long oa_user_console_elf_size;
extern const unsigned char oa_user_clock_elf[];
extern const unsigned long oa_user_clock_elf_size;
extern const unsigned char oa_user_init_elf[];
extern const unsigned long oa_user_init_elf_size;
extern const unsigned char oa_user_worker_elf[];
extern const unsigned long oa_user_worker_elf_size;
extern const unsigned char oa_user_shell_elf[];
extern const unsigned long oa_user_shell_elf_size;
extern const unsigned char oa_user_hello_elf[];
extern const unsigned long oa_user_hello_elf_size;
extern const unsigned char oa_user_vfs_elf[];
extern const unsigned long oa_user_vfs_elf_size;
extern const unsigned char oa_user_service_elf[];
extern const unsigned long oa_user_service_elf_size;
extern const unsigned char oa_user_shm_elf[];
extern const unsigned long oa_user_shm_elf_size;
extern const unsigned char oa_user_shm_peer_elf[];
extern const unsigned long oa_user_shm_peer_elf_size;
extern const unsigned char oa_user_captest_elf[];
extern const unsigned long oa_user_captest_elf_size;

typedef struct {
    const char *name;
    const unsigned char *elf;
    const unsigned long *size;
} mk_image_t;

static const mk_image_t g_images[] = {
    {"console", oa_user_console_elf, &oa_user_console_elf_size},
    {"clock", oa_user_clock_elf, &oa_user_clock_elf_size},
    {"init", oa_user_init_elf, &oa_user_init_elf_size},
    {"vfs", oa_user_vfs_elf, &oa_user_vfs_elf_size},
    {"worker", oa_user_worker_elf, &oa_user_worker_elf_size},
    {"service", oa_user_service_elf, &oa_user_service_elf_size},
    {"shell", oa_user_shell_elf, &oa_user_shell_elf_size},
    {"hello", oa_user_hello_elf, &oa_user_hello_elf_size},
    {"shm", oa_user_shm_elf, &oa_user_shm_elf_size},
    {"shm-peer", oa_user_shm_peer_elf, &oa_user_shm_peer_elf_size},
    {"captest", oa_user_captest_elf, &oa_user_captest_elf_size},
};

static unsigned int g_uart_irq = OA_MK_UART_IRQ_DEFAULT;
static unsigned int g_start_cpus = OA_MK_START_CPUS;
static oa_runtime_t g_kernel_runtime;
static oa_runtime_table_t g_kernel_caps;

static volatile unsigned long g_tlb_pending[OA_MK_CPUS][4];

static void tlb_pending_set(unsigned int cpu, unsigned int asid) {
    if (cpu >= OA_MK_CPUS || asid == 0 || asid >= 256) {
        return;
    }
    unsigned int word = asid >> 6;
    unsigned long bit = 1UL << (asid & 63);
    __sync_fetch_and_or(&g_tlb_pending[cpu][word], bit);
}

static void tlb_flush_pending(unsigned int cpu) {
    if (cpu >= OA_MK_CPUS) {
        return;
    }
    for (unsigned int word = 0; word < 4; word++) {
        unsigned long bits = g_tlb_pending[cpu][word];
        g_tlb_pending[cpu][word] = 0;
        for (unsigned int b = 0; b < 64; b++) {
            if ((bits & (1UL << b)) == 0) {
                continue;
            }
            unsigned int asid = word * 64 + b;
            if (asid == 0) {
                continue;
            }
            unsigned long value = (unsigned long)asid << 48;
            __asm__ volatile("tlbi aside1, %0" :: "r"(value) : "memory");
        }
    }
    cpu_barrier();
}

static void oa_kernel_tlb_shootdown(unsigned int asid, unsigned int cpu_mask) {
    unsigned int self = cpu_id();
    for (unsigned int cpu = 0; cpu < g_start_cpus && cpu < OA_MK_CPUS; cpu++) {
        if (cpu == self || (cpu_mask & (1u << cpu)) == 0) {
            continue;
        }
        tlb_pending_set(cpu, asid);
        __asm__ volatile("dsb sy" ::: "memory");
        intc_send_ipi(cpu, OA_MK_IPI_TLB);
    }
}

static oa_aspace_t g_idle_space;
static volatile int g_smp_sched;
static volatile unsigned long g_smp_user_sched;
static void *g_page_pool[OA_MK_PAGING_FRAMES];

void *oa_paging_alloc(unsigned long owner, unsigned long va, int write) {
    oa_fault_t fault = {owner, va, write, (int)timer_ticks()};
    int frame = vm_handle_page_fault(&fault);
    if (frame < 0 || frame >= OA_MK_PAGING_FRAMES) {
        return 0;
    }
    unsigned long evicted_owner = 0;
    unsigned long evicted_vaddr = 0;
    if (vm_take_evicted(&evicted_owner, &evicted_vaddr) &&
        evicted_owner != 0) {
        aspace_unmap_page((oa_aspace_t)evicted_owner, evicted_vaddr);
    }
    if (!g_page_pool[frame]) {
        g_page_pool[frame] = pmm_alloc();
        if (!g_page_pool[frame]) {
            vm_release_frame(frame);
            return 0;
        }
    }
    return g_page_pool[frame];
}

int oa_paging_owns(const void *page) {
    for (int i = 0; i < OA_MK_PAGING_FRAMES; i++) {
        if (g_page_pool[i] == page) {
            return 1;
        }
    }
    return 0;
}

void oa_paging_release(void *page) {
    for (int i = 0; i < OA_MK_PAGING_FRAMES; i++) {
        if (g_page_pool[i] == page) {
            vm_release_frame(i);
            return;
        }
    }
}

static void mk_secondary_init(unsigned int cpu) {
    (void)cpu;
    if (g_idle_space) {
        aspace_switch(g_idle_space);
    }
}

static void idle_common(void) {
    process_set_current(0);
    if (g_idle_space && aspace_current() != g_idle_space) {
        aspace_switch(g_idle_space);
    }
}

void oa_kernel_idle(void) __attribute__((noreturn));

void oa_kernel_idle(void) {
    idle_common();
    smp_unlock_all();
    cpu_irq_enable();
    for (;;) {
        cpu_wfi();
    }
}

void oa_kernel_idle_release(oa_aspace_t old_space) __attribute__((noreturn));

void oa_kernel_idle_release(oa_aspace_t old_space) {
    idle_common();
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

void oa_kernel_wake(int pid) {
    int affinity = process_affinity(pid);
    if (affinity == -22) {
        return;
    }
    unsigned int cpu = affinity < 0 ? 0U : (unsigned int)affinity;
    if (cpu >= g_start_cpus || (cpu != 0 && !g_smp_sched)) {
        return;
    }
    intc_send_ipi(cpu, OA_MK_IPI);
}

static const mk_image_t *find_image(const char *name) {
    for (unsigned long i = 0; i < sizeof(g_images) / sizeof(g_images[0]); i++) {
        if (strcmp(g_images[i].name, name) == 0) {
            if (!g_images[i].elf || !g_images[i].size ||
                *g_images[i].size == 0) {
                return 0;
            }
            return &g_images[i];
        }
    }
    return 0;
}


static const oa_kernel_device_app_t *find_device_app(const char *name) {
    if (!name) {
        return 0;
    }
    for (int i = 0; i < OA_KERNEL_DEVICE_APP_COUNT; i++) {
        const oa_kernel_device_app_t *app = &g_oa_kernel_device_apps[i];
        if (!app->name || strcmp(app->name, name) != 0 ||
            !app->elf || !app->size || *app->size == 0) {
            continue;
        }
        return app;
    }
    return 0;
}

extern char vector_table[];

int oa_kernel_pick_next(int current) {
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

static int current_pending_kill(void) {
    int pid = process_current();
    return pid > 0 && process_kill_pending(pid);
}

static void *svc_entry(void *frame) {
    smp_lock();
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        smp_unlock_all();
        return next;
    }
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
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        smp_unlock_all();
        return next;
    }
    if (ec == 0x24 || ec == 0x25) {
        unsigned long far;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            smp_unlock();
            return frame;
        }
    }
    int pid = process_current();
    serial_puts("[oa] fault pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" esr=");
    serial_putu((unsigned long long)esr);
    serial_putc('\n');
    void *next = mk_exit_current(-1);
    smp_unlock_all();
    return next;
}

static void *mk_schedule_cpu1(void *frame) {
    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }
    int next = oa_kernel_pick_next(cur);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        g_smp_user_sched = 1;
        return process_frame(next);
    }
    if (cur > 0 && process_is_available(cur)) {
        return frame;
    }
    if (cur > 0) {
        oa_kernel_idle();
    }
    return frame;
}

void *irq_entry(void *frame) {
    smp_lock();
    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    unsigned int irq = intc_ack();
    if ((mpidr & 0xFFUL) != 0) {
        if (irq < 1020) {
            if (irq == OA_MK_IPI_TLB) {
                tlb_flush_pending(cpu_id());
            } else {
                smp_handle_irq(irq);
            }
            intc_eoi(irq);
        }
        if (current_pending_kill()) {
            void *next = mk_exit_current(-9);
            smp_unlock_all();
            return next;
        }
        if (!g_smp_sched) {
            smp_unlock();
            return frame;
        }
        void *next_frame = mk_schedule_cpu1(frame);
        smp_unlock();
        return next_frame;
    }
    if (irq < 1020) {
        if (irq == OA_MK_IPI) {
            smp_handle_irq(irq);
        } else if (irq == OA_MK_IPI_TLB) {
            tlb_flush_pending(cpu_id());
        } else {
            irq_dispatch(irq);
        }
        intc_eoi(irq);
    }
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        smp_unlock_all();
        return next;
    }
    int current = process_current();
    if (current > 0) {
        process_set_frame(current, frame);
    }
    int next = oa_kernel_pick_next(current);
    if (next > 0 && next != current) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        smp_unlock();
        return process_frame(next);
    }
    smp_unlock();
    return frame;
}

static int start_image(const unsigned char *elf, unsigned long size,
                       const char *name, unsigned long device_pa,
                       unsigned long device_va, unsigned long device_size) {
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
        aspace_map_device(space, device_va, device_pa, device_size) != 0) {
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

int task_spawn_elf(const unsigned char *elf, unsigned long size,
                   const char *name) {
    if (!elf || size == 0 || !name || !name[0]) {
        return -22;
    }
    int pid = start_image(elf, size, name, 0, 0, 0);
    if (pid > 0) {
        process_set_parent(pid, 0);
        ipc_grant(pid, MK_EP_CONSOLE);
        ipc_grant(pid, MK_EP_VFS);
        ipc_grant(pid, MK_EP_SERVICE);
        oa_kernel_wake(pid);
    }
    return pid;
}

int task_spawn_image(const char *name) {
    const mk_image_t *image = find_image(name);
    if (image) {
        unsigned long pa = 0;
        unsigned long va = 0;
        unsigned long size = 0;
        (void)oa_kernel_app_mmio(name, &pa, &va, &size);
        int pid = start_image(image->elf, *image->size, image->name,
                              pa, va, size);
        if (pid > 0) {
            process_set_parent(pid, 0);
            if (strcmp(name, "vfs") == 0) {
                ipc_create(MK_EP_VFS, pid);
                ipc_grant(pid, MK_EP_VFS);
                ipc_grant(pid, MK_EP_CONSOLE);
                ipc_grant(pid, MK_EP_CLOCK);
                ipc_grant(pid, MK_EP_SERVICE);
            } else {
                ipc_grant(pid, MK_EP_CONSOLE);
                ipc_grant(pid, MK_EP_VFS);
                ipc_grant(pid, MK_EP_SERVICE);
            }
            oa_kernel_wake(pid);
        }
        return pid;
    }
    const oa_kernel_device_app_t *app = find_device_app(name);
    if (app) {
        int pid = start_image(app->elf, *app->size, app->name,
                              app->mmio_pa, app->mmio_va, app->mmio_size);
        if (pid > 0) {
            process_set_parent(pid, 0);
            ipc_create((unsigned int)app->endpoint, pid);
            ipc_grant(pid, (unsigned int)app->endpoint);
            ipc_grant(pid, MK_EP_CONSOLE);
            ipc_grant(pid, MK_EP_SERVICE);
            oa_kernel_wake(pid);
        }
        return pid;
    }
    return -22;
}

int task_kill(int pid) {
    if (pid <= 0 || pid == process_current()) {
        return -22;
    }
    oa_process_info_t info;
    if (process_info(pid, &info) != 0) {
        return -22;
    }
    int running_cpu = process_running_cpu(pid);
    if (info.state == 1 && running_cpu >= 0) {
        if (running_cpu == (int)cpu_id()) {
            return -16;
        }
        ipc_release(pid);
        irq_release(pid);
        notify_release(pid);
        shm_release(pid);
        if (process_mark_kill(pid) != 0) {
            return -22;
        }
        intc_send_ipi((unsigned int)running_cpu, OA_MK_IPI);
        return 0;
    }
    oa_aspace_t space = process_aspace(pid);
    ipc_release(pid);
    irq_release(pid);
    notify_release(pid);
    shm_release(pid);
    process_exit(pid, -9);
    if (space) {
        aspace_destroy(space);
    }
    process_reap_orphans();
    return 0;
}

void kernel_main(const oa_boot_info_t *boot) {
    serial_init_with_base(boot ? boot->uart_base : 0,
                          boot ? boot->uart_clock : 0);
    serial_puts("[oa] microkernel: boot\n");

    if (!boot || boot->ram_size == 0) {
        serial_puts("[oa] microkernel: no boot info\n");
        cpu_halt();
    }
    g_uart_irq = boot->uart_irq ? boot->uart_irq : OA_MK_UART_IRQ_DEFAULT;
    g_start_cpus = boot->smp_start_cpus ? boot->smp_start_cpus
                                        : OA_MK_START_CPUS;
    if (g_start_cpus > OA_MK_CPUS) {
        g_start_cpus = OA_MK_CPUS;
    }

    if (intc_init_with_base(boot->gicd_base, boot->gicc_base) != 0) {
        serial_puts("[oa] microkernel: intc init failed\n");
        cpu_halt();
    }
    if (exception_init() != 0 || irq_init() != 0) {
        serial_puts("[oa] microkernel: exception/irq init failed\n");
        cpu_halt();
    }

    if (pmm_init_map(&boot->memmap) != 0) {
        serial_puts("[oa] microkernel: pmm_init failed\n");
        cpu_halt();
    }
    if (mmu_init(&boot->mmu_map) != 0 || mmu_enable() != 0) {
        serial_puts("[oa] microkernel: mmu init failed\n");
        cpu_halt();
    }
    if (oa_board_init && oa_board_init() != 0) {
        serial_puts("[oa] microkernel: board init failed\n");
        cpu_halt();
    }
    if (process_init() != 0) {
        serial_puts("[oa] microkernel: process_init failed\n");
        cpu_halt();
    }
    aspace_set_tlb_hook(oa_kernel_tlb_shootdown);
    g_idle_space = aspace_create();
    if (!g_idle_space || aspace_switch(g_idle_space) != 0) {
        serial_puts("[oa] microkernel: idle aspace failed\n");
        cpu_halt();
    }
    vm_init(OA_MK_PAGING_FRAMES);
    vm_set_eviction(1);
    sched_reset_pid();
    if (runtime_kernel_init(&g_kernel_runtime, &g_kernel_caps) != OA_OK) {
        serial_puts("[oa] microkernel: kernel runtime init failed\n");
        cpu_halt();
    }
    if (syscall_init() != 0) {
        serial_puts("[oa] microkernel: syscall_init failed\n");
        cpu_halt();
    }
    cap_table_init();
    notify_init();
    notify_set_wake_hook(oa_kernel_wake);
    ipc_init();
    ipc_set_idle_hook(oa_kernel_idle);
    ipc_set_wake_hook(oa_kernel_wake);
    ipc_set_pick_hook(oa_kernel_pick_next);
    irq_set_event_hook(process_raise_event);


    int console_pid = start_image(oa_user_console_elf,
                                  oa_user_console_elf_size,
                                  "console", boot->uart_base, 0x48600000UL,
                                  4096);
    int clock_pid = start_image(oa_user_clock_elf,
                                oa_user_clock_elf_size,
                                "clock", 0, 0, 0);
    int init_pid = start_image(oa_user_init_elf,
                               oa_user_init_elf_size,
                               "init", 0, 0, 0);
    int device_pids[OA_KERNEL_DEVICE_APP_COUNT > 0
                        ? OA_KERNEL_DEVICE_APP_COUNT : 1];
    for (int i = 0; i < OA_KERNEL_DEVICE_APP_COUNT; i++) {
        const oa_kernel_device_app_t *app = &g_oa_kernel_device_apps[i];
        device_pids[i] = 0;
        if (!app->elf || !app->size || *app->size == 0) {
            continue;
        }
        device_pids[i] = start_image(app->elf, *app->size, app->name,
                                     app->mmio_pa, app->mmio_va,
                                     app->mmio_size);
    }
    unsigned long vfs_pa = 0;
    unsigned long vfs_va = 0;
    unsigned long vfs_size = 0;
    (void)oa_kernel_app_mmio("vfs", &vfs_pa, &vfs_va, &vfs_size);
    int vfs_pid = start_image(oa_user_vfs_elf,
                              oa_user_vfs_elf_size,
                              "vfs", vfs_pa, vfs_va, vfs_size);
    int worker_pid = start_image(oa_user_worker_elf,
                                 oa_user_worker_elf_size,
                                 "worker", 0, 0, 0);
    int service_pid = start_image(oa_user_service_elf,
                                  oa_user_service_elf_size,
                                  "service", 0, 0, 0);
    int shell_pid = start_image(oa_user_shell_elf,
                                oa_user_shell_elf_size,
                                "shell", 0, 0, 0);
    int captest_pid = start_image(oa_user_captest_elf,
                                   oa_user_captest_elf_size,
                                   "captest", 0, 0, 0);
    if (g_start_cpus > 1) {
        (void)process_set_affinity(worker_pid, 1);
        (void)process_set_affinity(shell_pid, 1);
    }

    ipc_create(MK_EP_CONSOLE, console_pid);
    ipc_create(MK_EP_CLOCK, clock_pid);
    ipc_create(MK_EP_SHELL, shell_pid);
    ipc_create(MK_EP_VFS, vfs_pid);
    ipc_create(MK_EP_SERVICE, service_pid);
    ipc_create(MK_EP_TEST, captest_pid);
    for (int i = 0; i < OA_KERNEL_DEVICE_APP_COUNT; i++) {
        if (device_pids[i] <= 0) {
            continue;
        }
        const oa_kernel_device_app_t *app = &g_oa_kernel_device_apps[i];
        ipc_create((unsigned int)app->endpoint, device_pids[i]);
        ipc_grant(device_pids[i], (unsigned int)app->endpoint);
        ipc_grant(device_pids[i], MK_EP_CONSOLE);
        ipc_grant(device_pids[i], MK_EP_SERVICE);
    }
    ipc_grant(console_pid, MK_EP_CONSOLE);
    ipc_grant(clock_pid, MK_EP_CLOCK);
    ipc_grant(clock_pid, MK_EP_CONSOLE);
    ipc_grant(init_pid, MK_EP_CONSOLE);
    ipc_grant(init_pid, MK_EP_CLOCK);
    ipc_grant(init_pid, MK_EP_SHELL);
    ipc_grant(init_pid, MK_EP_SERVICE);
    ipc_grant(vfs_pid, MK_EP_VFS);
    ipc_grant(vfs_pid, MK_EP_CONSOLE);
    ipc_grant(vfs_pid, MK_EP_CLOCK);
    ipc_grant(console_pid, MK_EP_SERVICE);
    ipc_grant(clock_pid, MK_EP_SERVICE);
    ipc_grant(vfs_pid, MK_EP_SERVICE);
    ipc_grant(worker_pid, MK_EP_CONSOLE);
    ipc_grant(service_pid, MK_EP_SERVICE);
    ipc_grant(service_pid, MK_EP_CONSOLE);
    ipc_grant(shell_pid, MK_EP_SERVICE);
    ipc_grant(shell_pid, MK_EP_SHELL);
    ipc_grant(captest_pid, MK_EP_TEST);
    ipc_grant(captest_pid, MK_EP_CONSOLE);
    if (irq_cap_grant(console_pid, g_uart_irq) != 0) {
        serial_puts("[oa] microkernel: uart irq cap failed\n");
    }
    mk_syscall_set_service(service_pid);
    mk_syscall_set_irq(MK_IRQ_ROLE_UART, g_uart_irq);
    mk_syscall_set_irq(MK_IRQ_ROLE_TIMER, boot->timer_irq);
    if (mk_syscall_init(console_pid, clock_pid) != 0) {
        serial_puts("[oa] microkernel: syscall-mk init failed\n");
        cpu_halt();
    }

    timer_init(OA_MK_TIMER_HZ);
    timer_start();
    if (timer_init_with_irq(boot->timer_irq) != 0) {
        serial_puts("[oa] microkernel: timer backend failed\n");
        cpu_halt();
    }
    exception_set_dispatch(irq_entry);
    if (smp_configure(boot->timer_irq, boot->mpidr_shift,
                      boot->psci_smc) != 0 ||
        smp_init(OA_MK_CPUS, g_start_cpus, vector_table, OA_MK_TIMER_HZ,
                 OA_MK_IPI, "[oa] mk smp", mk_secondary_init) != 0) {
        serial_puts("[oa] microkernel: smp init failed\n");
        cpu_halt();
    }
    if (g_start_cpus > 1 && smp_start() == 0 &&
        smp_selftest(SMP_SELFTEST_IPI) == 0) {
        g_smp_sched = 1;
    } else {
        g_smp_sched = 0;
        (void)process_set_affinity(worker_pid, 0);
        (void)process_set_affinity(shell_pid, 0);
    }
    if (g_smp_sched) {
        serial_puts("[oa] mk smp user cpu1\n");
    }
    exception_irq_enable();
    serial_puts("[oa] microkernel: ipc ready, entering user mode\n");
    cpu_halt();
}
