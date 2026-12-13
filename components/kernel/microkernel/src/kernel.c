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
#include "spinlock.h"
#include "sched.h"

#define OA_USER_STACK_TOP 0x48400000UL
#define OA_MK_TIMER_HZ 100
#define OA_MK_CPUS 4
#define OA_MK_STACK_SIZE 16384UL
#define OA_MK_START_CPUS 2
#define OA_BKL_NONE 0xFFFFFFFFU
#define OA_MK_IPI 1
#define OA_SCHED_PIDS 64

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

static int g_clock_pid;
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

static void switch_to(int pid) {
    process_set_current(pid);
    aspace_switch(process_aspace(pid));
    syscall_set_switch_frame(process_frame(pid));
}

static int mk_pick_next(int current) {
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
    int next = pid > 0 ? mk_pick_next(pid) : 0;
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

static long sys_ipc_reply(long msg_ptr, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_reply(msg_ptr);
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

static long sys_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)cpu_id();
}

static long sys_yield(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    int next = mk_pick_next(pid);
    if (next > 0) {
        switch_to(next);
    } else {
        oa_kernel_idle();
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
    bkl_lock();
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
    void *next = task_exit_current(-1);
    bkl_release_all();
    return next;
}

static void *mk_schedule_cpu1(void *frame) {
    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }
    int next = mk_pick_next(cur);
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
    int current = process_current();
    if (current > 0) {
        process_set_frame(current, frame);
    }
    int next = mk_pick_next(current);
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
        oa_kernel_wake(pid);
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
    g_idle_space = aspace_create();
    if (!g_idle_space || aspace_switch(g_idle_space) != 0) {
        serial_puts("[oa] microkernel: idle aspace failed\n");
        cpu_halt();
    }
    sched_reset_pid();
    if (syscall_init() != 0) {
        serial_puts("[oa] microkernel: syscall_init failed\n");
        cpu_halt();
    }
    ipc_init();
    ipc_set_idle_hook(oa_kernel_idle);
    ipc_set_wake_hook(oa_kernel_wake);
    ipc_set_pick_hook(mk_pick_next);

    syscall_register(MK_SYS_IPC_RECV, sys_ipc_recv);
    syscall_register(MK_SYS_IPC_REPLY, sys_ipc_reply);
    syscall_register(MK_SYS_IPC_CALL, sys_ipc_call);
    syscall_register(MK_SYS_CLOCK_GET, sys_clock_get);
    syscall_register(MK_SYS_TASK_INFO, sys_task_info);
    syscall_register(MK_SYS_SPAWN, sys_spawn);
    syscall_register(MK_SYS_YIELD, sys_yield);
    syscall_register(MK_SYS_EXIT, sys_exit);
    syscall_register(MK_SYS_GETCPU, sys_getcpu);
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
    (void)process_set_affinity(worker_pid, 1);
    (void)process_set_affinity(shell_pid, 1);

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
    g_clock_pid = clock_pid;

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
