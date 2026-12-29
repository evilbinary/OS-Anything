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
#include "klog.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "aspace.h"
#include "process.h"
#include "context.h"
#include "string.h"
#include "stdio.h"
#include "syscall.h"
#include "syscall_mk.h"
#include "mk_syscall.h"
#include "runtime_kernel.h"
#include "task_factory.h"
#include "timer.h"
#include "usercopy.h"
#include "smp.h"
#include "sched.h"
#include "sched.h"
#include "vm.h"
#define OA_MK_TIMER_HZ 1000
#define OA_MK_CPUS 4
#define OA_MK_START_CPUS 2
#define OA_MK_IPI 1
#define OA_MK_IPI_TLB 2
#define OA_MK_UART_IRQ_DEFAULT 33
#define OA_SCHED_PIDS 64
#define OA_MK_PAGING_FRAMES 1024

#if defined(__arm__) && !defined(__aarch64__)
#define OA_MK_ARM32 1
#endif

extern char __kernel_end[];
extern int oa_board_init(void) __attribute__((weak));

static unsigned int g_uart_irq = OA_MK_UART_IRQ_DEFAULT;
static unsigned int g_timer_irq = 27;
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
    __asm__ volatile("dsb ish" ::: "memory");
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
#ifdef OA_MK_ARM32
            __asm__ volatile("mcr p15, 0, %0, c8, c7, 2"
                             :: "r"(asid) : "memory");
#else
            unsigned long value = (unsigned long)asid << 48;
            __asm__ volatile("tlbi aside1, %0" :: "r"(value) : "memory");
#endif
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
        cpu_barrier();
        intc_send_ipi(cpu, OA_MK_IPI_TLB);
    }
}

static oa_aspace_t g_idle_space;
static volatile int g_smp_sched;
static volatile unsigned long g_smp_user_sched;
static void *g_page_pool[OA_MK_PAGING_FRAMES];
/* Per-CPU idle stacks.  A CPU must never idle on a process's kernel stack:
 * another CPU may reap/reuse that process's stack after it exits or is
 * migrated. */
static unsigned char g_idle_stacks[OA_MK_CPUS][16384]
    __attribute__((used, aligned(16)));

void *oa_paging_alloc(unsigned long owner, unsigned long va, int write) {
    oa_fault_t fault = {owner, va, write, (int)timer_ticks()};
    int frame = vm_handle_page_fault(&fault);
    if (frame < 0 || frame >= OA_MK_PAGING_FRAMES) {
        return 0;
    }
    unsigned long evicted_owner = 0;
    unsigned long evicted_vaddr = 0;
    if (vm_take_evicted(&evicted_owner, &evicted_vaddr)) {
        if (evicted_owner != 0) {
            aspace_unmap_page((oa_aspace_t)evicted_owner, evicted_vaddr);
        }
        if (g_page_pool[frame]) {
            pmm_release_page((unsigned long)g_page_pool[frame]);
            g_page_pool[frame] = 0;
        }
    } else if (g_page_pool[frame]) {
        return g_page_pool[frame];
    }
    g_page_pool[frame] = pmm_alloc();
    if (!g_page_pool[frame]) {
        vm_release_frame(frame);
        return 0;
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
            g_page_pool[i] = 0;
            vm_release_frame(i);
            pmm_release_page((unsigned long)page);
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

static unsigned long idle_stack_top(unsigned int cpu) {
    if (cpu >= OA_MK_CPUS) {
        cpu = 0;
    }
    return (unsigned long)&g_idle_stacks[cpu][0] + sizeof(g_idle_stacks[0]);
}

void oa_kernel_idle_body(oa_aspace_t old_space) __attribute__((noreturn, used));

void oa_kernel_idle_body(oa_aspace_t old_space) {
    idle_common();
    if (old_space) {
        aspace_destroy(old_space);
    }
    /* We are off the process kernel stack now, so it is safe to recycle any
     * retired stack and reap exited tasks on this CPU. */
    process_reap_orphans();
    smp_unlock_all();
    cpu_irq_enable();
    for (;;) {
        cpu_wfi();
    }
}

/* Switch SP to the per-CPU idle stack before entering the idle loop.  x0 is
 * the new stack top and x1 the aspace to destroy (0 to keep all spaces). */
__attribute__((naked, noreturn))
static void oa_kernel_idle_switch(unsigned long stack_top, oa_aspace_t old_space) {
#if defined(__aarch64__)
    __asm__ volatile(
        "mov sp, x0\n"
        "mov x0, x1\n"
        "b oa_kernel_idle_body\n");
#elif defined(__arm__)
    __asm__ volatile(
        "mov sp, r0\n"
        "mov r0, r1\n"
        "b oa_kernel_idle_body\n");
#else
    (void)stack_top;
    (void)old_space;
    for (;;) {
    }
#endif
}

void oa_kernel_idle(void) __attribute__((noreturn));

void oa_kernel_idle(void) {
    oa_kernel_idle_switch(idle_stack_top(cpu_id()), 0);
}

void oa_kernel_idle_release(oa_aspace_t old_space) __attribute__((noreturn));

void oa_kernel_idle_release(oa_aspace_t old_space) {
    oa_kernel_idle_switch(idle_stack_top(cpu_id()), old_space);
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
    process_reap_orphans();
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        smp_unlock_all();
        return next;
    }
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
    long ret = syscall_dispatch((unsigned int)nr,
                                (long)a0,
                                (long)a1,
                                (long)a2,
                                (long)a3,
                                (long)a4,
                                (long)a5);
    if (!mk_syscall_take_exec_pending()) {
        context_frame_set(frame, OA_CONTEXT_REG_RETURN, (unsigned long)ret);
    }
    void *next = syscall_take_switch_frame();
    smp_unlock();
    return next ? next : frame;
}

static void report_fault(int pid, unsigned long esr, unsigned long far,
                         unsigned long elr, unsigned long lr) {
    serial_puts("[oa] fault pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" esr=");
    serial_putu((unsigned long long)esr);
    serial_puts(" far=");
    serial_puthex((unsigned long long)far);
    if (elr != 0) {
        serial_puts(" elr=");
        serial_puthex((unsigned long long)elr);
    }
    if (lr != 0) {
        serial_puts(" lr=");
        serial_puthex((unsigned long long)lr);
    }
    serial_putc('\n');
    char line[128];
    int n = snprintf(line, sizeof(line),
                     "[oa] fault pid=%d esr=%lx far=%lx elr=%lx lr=%lx\n",
                     pid, esr, far, elr, lr);
    if (n > 0) {
        mk_klog_text(line, (unsigned long)n);
    }
}

void *sync_entry(void *frame) {
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
    if (ec == 0x15) {
        return svc_entry(frame);
    }
    unsigned long fault_pc = 0;
    unsigned long fault_lr = 0;
    (void)context_frame_get(frame, OA_CONTEXT_REG_PC, &fault_pc);
    (void)context_frame_get(frame, OA_CONTEXT_REG_LR, &fault_lr);
    smp_lock();
    if (current_pending_kill()) {
        void *next = mk_exit_current(-9);
        smp_unlock_all();
        return next;
    }
#ifdef OA_MK_ARM32
    if (ec == 0x24 || ec == 0x20) {
        unsigned long far = cpu_fault_addr(esr);
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            smp_unlock();
            return frame;
        }
        report_fault(process_current(), esr, far, fault_pc, fault_lr);
        void *next = mk_exit_current(-1);
        smp_unlock_all();
        return next;
    }
#elif defined(__aarch64__)
    if (ec == 0x24 || ec == 0x25) {
        unsigned long far = cpu_fault_addr(esr);
        if (aspace_handle_fault(aspace_current(), far) == 0) {
            smp_unlock();
            return frame;
        }
        report_fault(process_current(), esr, far, fault_pc, fault_lr);
        void *next = mk_exit_current(-1);
        smp_unlock_all();
        return next;
    }
#endif
    report_fault(process_current(), esr, cpu_fault_addr(esr), fault_pc,
                 fault_lr);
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
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            g_smp_user_sched = 1;
            return next_frame;
        }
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
    process_reap_orphans();
    /* Logical CPU 0 vs AP must use cpu_id(): SC8280XP/DynamIQ encodes the
     * core number in MPIDR Aff1 while Aff0 stays 0 on every core. */
    int is_ap = cpu_id() != 0;
    unsigned int irq = intc_ack();
    if (is_ap) {
        if (irq < 1020) {
            if (irq == OA_MK_IPI_TLB) {
                tlb_flush_pending(cpu_id());
            } else {
                smp_handle_irq(irq);
            }
            if (irq == g_timer_irq) {
                process_account_tick();
                process_wake_expired(timer_ticks());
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
        if (irq == g_timer_irq) {
            process_account_tick();
            process_wake_expired(timer_ticks());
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
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            smp_unlock();
            return next_frame;
        }
    }
    smp_unlock();
    return frame;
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
    /* BCM2836/2837 (raspi2/3) routes CNTV through local IRQ 0, so 0 is a
     * valid hardware timer IRQ there; other platforms keep the legacy
     * default when the boot info leaves timer_irq unset. */
    if (boot->timer_irq ||
        boot->platform_id == 0x2836 || boot->platform_id == 0x2837) {
        g_timer_irq = boot->timer_irq;
    }
    g_start_cpus = boot->smp_start_cpus ? boot->smp_start_cpus
                                        : OA_MK_START_CPUS;
    if (g_start_cpus > OA_MK_CPUS) {
        g_start_cpus = OA_MK_CPUS;
    }
    klog_info("microkernel: ram=%u MiB cpus=%u",
              (unsigned int)(boot->ram_size >> 20), g_start_cpus);

    if (intc_init_with_base(boot->gicd_base, boot->gicc_base) != 0) {
        serial_puts("[oa] microkernel: intc init failed\n");
        cpu_halt();
    }
    if (exception_init() != 0 || irq_init() != 0) {
        serial_puts("[oa] microkernel: exception/irq init failed\n");
        cpu_halt();
    }

    cpu_counter_user_enable();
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
    serial_puts("[oa] context ok capacity=");
    serial_putu(context_capacity());
    serial_puts(" caps=0x");
    serial_puthex(context_caps());
    serial_putc('\n');
    aspace_set_tlb_hook(oa_kernel_tlb_shootdown);
#if defined(__aarch64__)
    aspace_set_platform_map(&boot->mmu_map);
#endif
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

    mk_syscall_set_irq(MK_IRQ_ROLE_UART, g_uart_irq);
    mk_syscall_set_irq(MK_IRQ_ROLE_TIMER, boot->timer_irq);
    if (mk_syscall_init() != 0) {
        serial_puts("[oa] microkernel: syscall-mk init failed\n");
        cpu_halt();
    }
    task_factory_set_boot_uart(boot->uart_base, 0x48600000UL, 4096, g_uart_irq);
    int init_pid = task_spawn_image("init");
    if (init_pid <= 0) {
        serial_puts("[oa] microkernel: init spawn failed\n");
        cpu_halt();
    }
    mk_syscall_set_init(init_pid);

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
                 OA_MK_IPI, OA_MK_IPI_TLB, "[oa] mk smp",
                 mk_secondary_init) != 0) {
        serial_puts("[oa] microkernel: smp init failed\n");
        cpu_halt();
    }
    if (g_start_cpus > 1 && smp_start() == 0 &&
        smp_selftest(SMP_SELFTEST_IPI) == 0) {
        g_smp_sched = 1;
    } else {
        g_smp_sched = 0;
    }
    if (g_smp_sched) {
        serial_puts("[oa] mk smp user cpu1\n");
    }
    serial_puts("[oa] microkernel: ipc ready, entering user mode\n");
    exception_irq_enable();
    cpu_halt();
}
