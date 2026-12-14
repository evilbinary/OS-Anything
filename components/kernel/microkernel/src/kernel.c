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
#include "runtime_kernel.h"
#include "timer.h"
#include "usercopy.h"
#include "spinlock.h"
#include "sched.h"
#include "sched.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_TIMER_HZ 100
#define OA_MK_CPUS 4
#define OA_MK_STACK_SIZE 16384UL
#define OA_MK_START_CPUS 2
#define OA_BKL_NONE 0xFFFFFFFFU
#define OA_MK_IPI 1
#define OA_MK_UART_IRQ 33
#define OA_SCHED_PIDS 64

extern char __kernel_end[];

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
};

static int g_console_pid;
static oa_runtime_t g_kernel_runtime;
static oa_runtime_table_t g_kernel_caps;

static void uart_irq(unsigned int irq, void *arg) {
    (void)irq;
    (void)arg;
    /* PL011 RX is level-triggered: mask it until console drains the FIFO and
     * arms the next wait, otherwise the IRQ re-fires before EL0 can progress. */
    irq_disable(OA_MK_UART_IRQ);
    if (g_console_pid > 0) {
        process_raise_event(g_console_pid, MK_EVENT_UART);
    }
}

void oa_kernel_event_rearm(int pid, unsigned long mask) {
    if (pid == g_console_pid && (mask & MK_EVENT_UART) != 0) {
        irq_enable(OA_MK_UART_IRQ);
    }
}
static oa_aspace_t g_idle_space;
static unsigned char g_smp_stacks[OA_MK_CPUS][OA_MK_STACK_SIZE]
    __attribute__((used, aligned(16)));
static volatile unsigned long g_smp_ready;
static volatile unsigned long g_smp_cpu1_id;
static volatile unsigned long g_smp_timer;
static volatile unsigned long g_smp_ipi;
static volatile int g_smp_sched;
static volatile unsigned long g_smp_user_sched;
static spinlock_t g_bkl = SPINLOCK_INIT;
static volatile unsigned int g_bkl_owner = OA_BKL_NONE;
static volatile unsigned int g_bkl_depth;

static void bkl_lock(void) {
    unsigned int cpu = cpu_id();
    if (g_bkl_owner == cpu) {
        g_bkl_depth++;
        return;
    }
    spin_lock(&g_bkl);
    g_bkl_owner = cpu;
    g_bkl_depth = 1;
}

static void bkl_unlock(void) {
    unsigned int cpu = cpu_id();
    if (g_bkl_owner != cpu || g_bkl_depth == 0) {
        return;
    }
    if (--g_bkl_depth != 0) {
        return;
    }
    g_bkl_owner = OA_BKL_NONE;
    spin_unlock(&g_bkl);
}

static void bkl_release_all(void) {
    unsigned int cpu = cpu_id();
    if (g_bkl_owner == cpu && g_bkl_depth != 0) {
        g_bkl_depth = 0;
        g_bkl_owner = OA_BKL_NONE;
        spin_unlock(&g_bkl);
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
    bkl_release_all();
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
    bkl_release_all();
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
    if (cpu >= OA_MK_START_CPUS || (cpu != 0 && !g_smp_sched)) {
        return;
    }
    intc_send_ipi(cpu, OA_MK_IPI);
}

static const mk_image_t *find_image(const char *name) {
    for (unsigned long i = 0; i < sizeof(g_images) / sizeof(g_images[0]); i++) {
        if (strcmp(g_images[i].name, name) == 0) {
            return &g_images[i];
        }
    }
    return 0;
}

extern char vector_table[];

static unsigned long psci_cpu_on(unsigned long target, unsigned long entry,
                                 unsigned long context) {
    register unsigned long x0 asm("x0") = 0xC4000003UL;
    register unsigned long x1 asm("x1") = target;
    register unsigned long x2 asm("x2") = entry;
    register unsigned long x3 asm("x3") = context;
    asm volatile("hvc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3)
                 : "memory");
    return x0;
}

static void secondary_main(unsigned long cpu) __attribute__((used));

__attribute__((naked)) static void secondary_entry(unsigned long cpu) {
    __asm__ volatile(
        "msr spsel, #1\n"
        "adrp x1, g_smp_stacks\n"
        "add x1, x1, :lo12:g_smp_stacks\n"
        "lsl x2, x0, #14\n"
        "add x1, x1, x2\n"
        "add x1, x1, #16384\n"
        "mov sp, x1\n"
        "b secondary_main\n");
}

static void secondary_main(unsigned long cpu) {
    if (cpu >= OA_MK_CPUS) {
        for (;;) {
            __asm__ volatile("wfi");
        }
    }
    __asm__ volatile("msr daifset, #0xf");
    __asm__ volatile("msr vbar_el1, %0" :: "r"((unsigned long)vector_table));
    __asm__ volatile("dsb sy" ::: "memory");
    if (mmu_init() != 0 || mmu_enable() != 0) {
        for (;;) {
            __asm__ volatile("wfi");
        }
    }
    if (g_idle_space) {
        aspace_switch(g_idle_space);
    }
    serial_puts("[oa] mk smp mmu ok\n");
    g_smp_cpu1_id = cpu_id();
    intc_cpu_init();
    intc_enable(30);
    intc_enable(OA_MK_IPI);
    serial_puts("[oa] mk smp gic ok\n");
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    unsigned long interval = freq / OA_MK_TIMER_HZ;
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(interval));
    __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1UL));
    __asm__ volatile("dsb sy" ::: "memory");
    g_smp_ready = cpu + 1;
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("msr daifclr, #2" ::: "memory");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static int smp_start_secondaries(void) {
    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    for (unsigned long cpu = 1; cpu < OA_MK_START_CPUS; cpu++) {
        unsigned long target = (mpidr & 0x00FFFFFFUL & ~0xFFUL) | cpu;
        unsigned long rc = psci_cpu_on(target, (unsigned long)&secondary_entry, cpu);
        if (rc != 0) {
            serial_puts("[oa] mk smp cpu_on failed ");
            serial_putu(rc);
            serial_puts("\n");
            return -1;
        }
    }
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        if (g_smp_ready) {
            break;
        }
    }
    if (!g_smp_ready) {
        serial_puts("[oa] mk smp cpu1 timeout\n");
        return -1;
    }
    serial_puts("[oa] mk smp cpu1 ready\n");
    serial_puts("[oa] mk smp cpu1 id ");
    serial_putu(g_smp_cpu1_id);
    serial_puts("\n");
    intc_enable(OA_MK_IPI);
    g_smp_ipi = 0;
    intc_send_ipi(1, OA_MK_IPI);
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        if (g_smp_ipi) {
            break;
        }
    }
    if (!g_smp_ipi) {
        serial_puts("[oa] mk smp ipi timeout\n");
        return -1;
    }
    serial_puts("[oa] mk smp ipi ok\n");
    return 0;
}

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
    bkl_lock();
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        bkl_release_all();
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
    bkl_unlock();
    return next ? next : frame;
}

void *sync_entry(void *frame) {
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
    if (ec == 0x15) {
        return svc_entry(frame);
    }
    bkl_lock();
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        bkl_release_all();
        return next;
    }
    if (ec == 0x24 || ec == 0x25) {
        unsigned long far;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            bkl_unlock();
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
    bkl_release_all();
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
        if (!g_smp_user_sched) {
            g_smp_user_sched = 1;
            serial_puts("[oa] mk smp user cpu1\n");
        }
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
    bkl_lock();
    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    unsigned int irq = intc_ack();
    if ((mpidr & 0xFFUL) != 0) {
        if (irq < 1020) {
            if (irq == 30) {
                g_smp_timer++;
                unsigned long freq;
                __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
                unsigned long interval = freq / OA_MK_TIMER_HZ;
                __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(interval));
                __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1UL));
            } else if (irq == OA_MK_IPI) {
                g_smp_ipi++;
            }
            intc_eoi(irq);
        }
        if (current_pending_kill()) {
            void *next = mk_exit_current(-9);
            bkl_release_all();
            return next;
        }
        if (!g_smp_sched) {
            bkl_unlock();
            return frame;
        }
        void *next_frame = mk_schedule_cpu1(frame);
        bkl_unlock();
        return next_frame;
    }
    if (irq < 1020) {
        if (irq == OA_MK_IPI) {
            g_smp_ipi++;
        } else {
            irq_dispatch(irq);
        }
        intc_eoi(irq);
    }
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        bkl_release_all();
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
        bkl_unlock();
        return process_frame(next);
    }
    bkl_unlock();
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
    if (!image) {
        return -22;
    }
    if (strcmp(name, "hello") != 0 && strcmp(name, "worker") != 0 &&
        strcmp(name, "vfs") != 0) {
        return -1;
    }
    int is_vfs = strcmp(name, "vfs") == 0;
    unsigned long device_pa = is_vfs ? 0x0A000000UL : 0;
    unsigned long device_va = is_vfs ? 0x48600000UL : 0;
    unsigned long device_size = is_vfs ? 0x4000UL : 0;
    int pid = start_image(image->elf, *image->size, image->name, device_pa,
                          device_va, device_size);
    if (pid > 0) {
        process_set_parent(pid, 0);
        if (is_vfs) {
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
        if (process_mark_kill(pid) != 0) {
            return -22;
        }
        intc_send_ipi((unsigned int)running_cpu, OA_MK_IPI);
        return 0;
    }
    oa_aspace_t space = process_aspace(pid);
    ipc_release(pid);
    process_exit(pid, -9);
    if (space) {
        aspace_destroy(space);
    }
    process_reap_orphans();
    return 0;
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
    g_idle_space = aspace_create();
    if (!g_idle_space || aspace_switch(g_idle_space) != 0) {
        serial_puts("[oa] microkernel: idle aspace failed\n");
        cpu_halt();
    }
    sched_reset_pid();
    if (runtime_kernel_init(&g_kernel_runtime, &g_kernel_caps) != OA_OK) {
        serial_puts("[oa] microkernel: kernel runtime init failed\n");
        cpu_halt();
    }
    if (syscall_init() != 0) {
        serial_puts("[oa] microkernel: syscall_init failed\n");
        cpu_halt();
    }
    ipc_init();
    ipc_set_idle_hook(oa_kernel_idle);
    ipc_set_wake_hook(oa_kernel_wake);
    ipc_set_pick_hook(oa_kernel_pick_next);


    int console_pid = start_image(oa_user_console_elf,
                                  oa_user_console_elf_size,
                                  "console", 0x09000000UL, 0x48600000UL, 4096);
    int clock_pid = start_image(oa_user_clock_elf,
                                oa_user_clock_elf_size,
                                "clock", 0, 0, 0);
    int init_pid = start_image(oa_user_init_elf,
                               oa_user_init_elf_size,
                               "init", 0, 0, 0);
    int vfs_pid = start_image(oa_user_vfs_elf,
                              oa_user_vfs_elf_size,
                              "vfs", 0x0a000000UL, 0x48600000UL, 0x4000UL);
    int worker_pid = start_image(oa_user_worker_elf,
                                 oa_user_worker_elf_size,
                                 "worker", 0, 0, 0);
    int service_pid = start_image(oa_user_service_elf,
                                  oa_user_service_elf_size,
                                  "service", 0, 0, 0);
    int shell_pid = start_image(oa_user_shell_elf,
                                oa_user_shell_elf_size,
                                "shell", 0, 0, 0);
    (void)process_set_affinity(worker_pid, 1);
    (void)process_set_affinity(shell_pid, 1);

    ipc_create(MK_EP_CONSOLE, console_pid);
    ipc_create(MK_EP_CLOCK, clock_pid);
    ipc_create(MK_EP_SHELL, shell_pid);
    ipc_create(MK_EP_VFS, vfs_pid);
    ipc_create(MK_EP_SERVICE, service_pid);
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
    g_console_pid = console_pid;
    mk_syscall_set_service(service_pid);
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
    if (smp_start_secondaries() == 0) {
        g_smp_sched = 1;
    } else {
        (void)process_set_affinity(worker_pid, 0);
        (void)process_set_affinity(shell_pid, 0);
    }
    exception_irq_enable();
    serial_puts("[oa] microkernel: ipc ready, entering user mode\n");
    cpu_halt();
}
