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
#include "syscall.h"
#include "posix.h"
#include "vfs.h"
#include "block.h"
#include "usercopy.h"
#include "kernel.h"
#include "spinlock.h"

#define OA_TASKS 2
#define OA_USER_STACK_TOP 0x48400000UL
#define OA_EXEC_BUF_SIZE (256UL * 1024UL)
#define OA_ARG_MAX 8

#define OA_SMP_CPUS 4
#define OA_SMP_STACK_SIZE 16384UL
#define OA_SMP_START_CPUS 2
#define OA_BKL_NONE 0xFFFFFFFFU

extern char vector_table[];

static unsigned char g_smp_stacks[OA_SMP_CPUS][OA_SMP_STACK_SIZE]
    __attribute__((used, aligned(16)));
static volatile unsigned long g_smp_ready;
static volatile unsigned long g_smp_cpu1_id;
static volatile unsigned long g_smp_gic;
static volatile unsigned long g_smp_ipi;
static volatile unsigned long g_smp_timer;
static spinlock_t g_smp_lock = SPINLOCK_INIT;
/* Big Kernel Lock: serializes SVC/IRQ/fault paths across CPUs. Recursive so a
 * page fault raised by a syscall can re-enter the fault handler safely. */
static spinlock_t g_bkl = SPINLOCK_INIT;
static volatile unsigned int g_bkl_owner = OA_BKL_NONE;
static volatile unsigned int g_bkl_depth;
static volatile unsigned long g_smp_counter;
static volatile unsigned long g_smp_race;
static volatile unsigned long g_smp_ping;
static volatile unsigned long g_smp_in_critical;
static volatile unsigned long g_smp_lock_test;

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
    if (cpu >= OA_SMP_CPUS) {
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
    serial_puts("[oa] smp mmu ok\n");
    g_smp_cpu1_id = cpu_id();
    __asm__ volatile("dsb sy" ::: "memory");
    g_smp_ready = cpu + 1;
    __asm__ volatile("dsb sy" ::: "memory");
    intc_cpu_init();
    intc_enable(30);
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    unsigned long interval = freq / 4UL;
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(interval));
    __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1UL));
    g_smp_gic = 1;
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
    for (unsigned long cpu = 1; cpu < OA_SMP_START_CPUS; cpu++) {
        unsigned long target = (mpidr & 0x00FFFFFFUL & ~0xFFUL) | cpu;
        unsigned long rc = psci_cpu_on(target, (unsigned long)&secondary_entry, cpu);
        if (rc != 0) {
            serial_puts("[oa] smp cpu_on failed ");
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
    if (g_smp_ready) {
        serial_puts("[oa] smp cpu1 ready\n");
        serial_puts("[oa] smp cpu1 id ");
        serial_putu(g_smp_cpu1_id);
        serial_puts("\n");
    } else {
        serial_puts("[oa] smp cpu1 timeout\n");
        return -1;
    }
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        if (g_smp_gic) {
            break;
        }
    }
    if (!g_smp_gic) {
        serial_puts("[oa] smp gic timeout\n");
        return -1;
    }
    serial_puts("[oa] smp gic ok\n");
    intc_enable(0);
    intc_send_ipi(1, 0);
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        if (g_smp_ipi) {
            break;
        }
    }
    if (g_smp_ipi) {
        serial_puts("[oa] smp ipi ok\n");
    } else {
        serial_puts("[oa] smp ipi timeout\n");
        return -1;
    }
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        if (g_smp_timer) {
            break;
        }
    }
    if (g_smp_timer) {
        serial_puts("[oa] smp timer ok\n");
    } else {
        serial_puts("[oa] smp timer timeout\n");
        return -1;
    }
    g_smp_counter = 0;
    g_smp_race = 0;
    g_smp_in_critical = 0;
    g_smp_ping = 1000;
    g_smp_lock_test = 1;
    intc_send_ipi(1, 0);
    for (unsigned long i = 0; i < 1000; i++) {
        spin_lock(&g_smp_lock);
        if (g_smp_in_critical) {
            g_smp_race = 1;
        }
        g_smp_in_critical = 1;
        for (volatile unsigned long d = 0; d < 200; d++) {
        }
        g_smp_counter++;
        g_smp_in_critical = 0;
        spin_unlock(&g_smp_lock);
    }
    for (volatile unsigned long spin = 0; spin < 400000000UL; spin++) {
        if (g_smp_ping == 0) {
            break;
        }
    }
    g_smp_lock_test = 0;
    if (g_smp_ping == 0 && g_smp_counter == 2000 && !g_smp_race) {
        serial_puts("[oa] smp lock ok\n");
        return 0;
    }
    serial_puts("[oa] smp lock failed counter=");
    serial_putu(g_smp_counter);
    serial_puts(" race=");
    serial_putu(g_smp_race);
    serial_puts("\n");
    return -1;
}
#define OA_ARG_LEN 96

extern char __kernel_end[];
extern const unsigned char oa_init_elf[];
extern const unsigned long oa_init_elf_size;

static unsigned char g_exec_buf[OA_EXEC_BUF_SIZE] __attribute__((aligned(16)));
static char g_arg_strings[OA_ARG_MAX][OA_ARG_LEN];
static char g_env_strings[OA_ARG_MAX][OA_ARG_LEN];
static unsigned char g_block_sector[512] __attribute__((aligned(16)));
static oa_task_t g_tasks[OA_TASKS];
static unsigned long long g_user_tick;
static int g_user_tick_pid;
static void *g_svc_frame;
static int g_exec_pending;
static oa_aspace_t g_idle_space;
static volatile int g_smp_sched;
static volatile unsigned long g_smp_user_sched;

void oa_kernel_idle_release(oa_aspace_t old_space) __attribute__((noreturn));

void oa_kernel_idle_release(oa_aspace_t old_space) {
    process_set_current(0);
    if (g_idle_space && aspace_current() != g_idle_space) {
        aspace_switch(g_idle_space);
    }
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

void *memcpy(void *dst, const void *src, unsigned long n);

static void block_selftest(void) {
    if (block_init() != 0) {
        serial_puts("[oa] block init failed\n");
        return;
    }
    serial_puts("[oa] block capacity=");
    serial_putu(block_capacity());
    serial_putc('\n');

    if (block_read(1000, 1, g_block_sector) != 0) {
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
    if (block_write(1000, 1, g_block_sector) != 0) {
        serial_puts("[oa] block write failed\n");
        return;
    }
    if (block_read(1000, 1, g_block_sector) != 0) {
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

static long sys_pid(long ptr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    unsigned long long tick = timer_ticks();
    if (pid > 0 && (pid != g_user_tick_pid || g_user_tick != tick)) {
        g_user_tick_pid = pid;
        g_user_tick = tick;
        unsigned long magic = *(volatile unsigned long *)0x48400000UL;
        unsigned long mapped = 0;
        if (ptr) {
            copy_from_user(&mapped, (const void *)ptr, sizeof(mapped));
        }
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

static long sys_ticks(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)timer_ticks();
}

static int ps_append(char *buf, int pos, int max, const char *text) {
    while (*text && pos < max) {
        buf[pos++] = *text++;
    }
    return pos;
}

static int ps_number(char *buf, int pos, int max, long value) {
    char tmp[24];
    int n = 0;
    if (value < 0) {
        if (pos < max) {
            buf[pos++] = '-';
        }
        value = -value;
    }
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos < max) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

static const char *ps_state(int state) {
    switch (state) {
        case 1: return "runnable";
        case 2: return "blocked";
        case 3: return "dead";
        case 4: return "stopped";
        default: return "unknown";
    }
}

static long sys_ps(long buf, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return -22;
    }
    char kbuf[512];
    int max = (int)sizeof(kbuf);
    int pos = ps_append(kbuf, 0, max, "PID PPID STATE    EXIT\n");
    int current = process_current();
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_process_info_t info;
        if (process_info(pid, &info) != 0) {
            continue;
        }
        pos = ps_number(kbuf, pos, max, info.pid);
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_number(kbuf, pos, max, info.parent);
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_append(kbuf, pos, max, ps_state(info.state));
        pos = ps_append(kbuf, pos, max, " ");
        pos = ps_number(kbuf, pos, max, info.exit_code);
        if (pid == current) {
            pos = ps_append(kbuf, pos, max, " *");
        }
        pos = ps_append(kbuf, pos, max, "\n");
    }
    if ((long)pos > len) {
        pos = (int)len;
    }
    if (copy_to_user((void *)buf, kbuf, (unsigned long)pos) != 0) {
        return -14;
    }
    return pos;
}

static long sys_poweroff(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    serial_puts("[oa] poweroff\n");
    register unsigned long x0 asm("x0") = 0x84000008UL;
    asm volatile("hvc #0" : "+r"(x0) : : "memory");
    cpu_halt();
}

static unsigned long arg_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int copy_user_string(char *dst, unsigned long size, const char *src) {
    if (!dst || size == 0 || !src) {
        return -22;
    }
    for (unsigned long i = 0; i + 1 < size; i++) {
        char c = 0;
        if (copy_from_user(&c, src + i, 1) != 0) {
            return -14;
        }
        dst[i] = c;
        if (c == 0) {
            return 0;
        }
    }
    dst[size - 1] = 0;
    return -36;
}

static int collect_user_strings(const char *const src[],
                                char dst[][OA_ARG_LEN],
                                int max) {
    if (!src) {
        return 0;
    }
    int n = 0;
    for (; n < max; n++) {
        unsigned long ptr = 0;
        if (copy_from_user(&ptr, (const void *)(src + n), sizeof(ptr)) != 0) {
            return -14;
        }
        if (ptr == 0) {
            break;
        }
        if (copy_user_string(dst[n], OA_ARG_LEN, (const char *)ptr) != 0) {
            return -14;
        }
    }
    return n;
}

static unsigned long build_user_args(unsigned long top,
                                     int argc,
                                     int envc,
                                     unsigned long *argv_out,
                                     unsigned long *envp_out) {
    unsigned long ptr_bytes = (unsigned long)(argc + 1 + envc + 1) * 8UL;
    unsigned long str_bytes = 0;
    for (int i = 0; i < argc; i++) {
        str_bytes += arg_len(g_arg_strings[i]) + 1;
    }
    for (int i = 0; i < envc; i++) {
        str_bytes += arg_len(g_env_strings[i]) + 1;
    }
    unsigned long total = ptr_bytes + str_bytes;
    if (total + 64 > OA_USER_STACK_TOP - 0x48200000UL) {
        return 0;
    }
    unsigned long sp = (top - total) & ~15UL;
    unsigned long *ptrs = (unsigned long *)sp;
    unsigned long addr = sp + ptr_bytes;
    for (int i = 0; i < argc; i++) {
        unsigned long len = arg_len(g_arg_strings[i]) + 1;
        ptrs[i] = addr;
        memcpy((void *)addr, g_arg_strings[i], len);
        addr += len;
    }
    ptrs[argc] = 0;
    unsigned long *envs = (unsigned long *)(sp + (unsigned long)(argc + 1) * 8UL);
    for (int i = 0; i < envc; i++) {
        unsigned long len = arg_len(g_env_strings[i]) + 1;
        envs[i] = addr;
        memcpy((void *)addr, g_env_strings[i], len);
        addr += len;
    }
    envs[envc] = 0;
    *argv_out = sp;
    *envp_out = (unsigned long)envs;
    return sp;
}

int oa_kernel_spawn(const char *path, const char *const argv[], const char *const envp[]) {
    int pid = process_current();
    if (pid <= 0 || !path || !path[0]) {
        return -22;
    }
    int argc = collect_user_strings(argv, g_arg_strings, OA_ARG_MAX);
    if (argc < 0) {
        return argc;
    }
    int envc = collect_user_strings(envp, g_env_strings, OA_ARG_MAX);
    if (envc < 0) {
        return envc;
    }

    int fd = vfs_open(pid, path, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    unsigned long total = 0;
    while (total < sizeof(g_exec_buf)) {
        long n = vfs_read(pid, fd, g_exec_buf + total, sizeof(g_exec_buf) - total);
        if (n < 0) {
            vfs_close(pid, fd);
            return (int)n;
        }
        if (n == 0) {
            break;
        }
        total += (unsigned long)n;
    }
    vfs_close(pid, fd);
    if (total == 0) {
        return -22;
    }

    oa_aspace_t prev = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        return -12;
    }
    if (aspace_switch(space) != 0) {
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    int rc = loader_load(g_exec_buf, total, &image);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    if (rc != 0) {
        if (prev) {
            aspace_switch(prev);
        }
        aspace_destroy(space);
        return rc;
    }
    aspace_protect_code(space);
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    unsigned long sp = build_user_args(
        OA_USER_STACK_TOP, argc, envc, &argv_va, &envp_va);
    if (sp == 0) {
        if (prev) {
            aspace_switch(prev);
        }
        aspace_destroy(space);
        return -7;
    }
    if (prev) {
        aspace_switch(prev);
    }
    int child = process_create_user((void (*)(void *))image.entry,
                                    0,
                                    (void *)sp,
                                    space);
    if (child < 0) {
        aspace_destroy(space);
        return child;
    }
    process_set_user_args(child, (unsigned long)argc, argv_va, envp_va);
    oa_aspace_t parent = aspace_current();
    if (aspace_switch(space) == 0) {
        *(volatile unsigned long *)0x48400000UL = 0x5000UL + (unsigned long)child;
        aspace_switch(parent);
    }
    return child;
}

int oa_kernel_execve(const char *path, const char *const argv[], const char *const envp[]) {
    int pid = process_current();
    if (pid <= 0 || !path || !path[0]) {
        return -22;
    }
    int argc = collect_user_strings(argv, g_arg_strings, OA_ARG_MAX);
    if (argc < 0) {
        return argc;
    }
    int envc = collect_user_strings(envp, g_env_strings, OA_ARG_MAX);
    if (envc < 0) {
        return envc;
    }
    int fd = vfs_open(pid, path, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    unsigned long total = 0;
    while (total < sizeof(g_exec_buf)) {
        long n = vfs_read(pid, fd, g_exec_buf + total, sizeof(g_exec_buf) - total);
        if (n < 0) {
            vfs_close(pid, fd);
            return (int)n;
        }
        if (n == 0) {
            break;
        }
        total += (unsigned long)n;
    }
    vfs_close(pid, fd);
    if (total == 0) {
        return -22;
    }

    oa_aspace_t old = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        return -12;
    }
    if (aspace_switch(space) != 0) {
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    int rc = loader_load(g_exec_buf, total, &image);
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    if (rc != 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return rc;
    }
    aspace_protect_code(space);
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    unsigned long sp = build_user_args(
        OA_USER_STACK_TOP, argc, envc, &argv_va, &envp_va);
    if (sp == 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -7;
    }
    *(volatile unsigned long *)0x48400000UL = 0x5000UL + (unsigned long)pid;
    if (process_set_aspace(pid, space) != 0) {
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -22;
    }
    if (!g_svc_frame) {
        process_set_aspace(pid, old);
        if (old) {
            aspace_switch(old);
        }
        aspace_destroy(space);
        return -22;
    }
    if (old) {
        aspace_destroy(old);
    }
    unsigned long *uf = (unsigned long *)g_svc_frame;
    uf[0] = (unsigned long)argc;
    uf[1] = argv_va;
    uf[2] = envp_va;
    uf[29] = 0;
    uf[30] = 0;
    uf[31] = image.entry;
    uf[32] = 0;
    uf[33] = sp;
    g_exec_pending = 1;
    return 0;
}

void *svc_entry(void *frame) {
    bkl_lock();
    int pid = process_current();
    if (pid > 0) {
        process_set_frame(pid, frame);
    }
    g_svc_frame = frame;
    unsigned long *f = (unsigned long *)frame;
    syscall_take_switch_frame();
    long ret = syscall_dispatch((unsigned int)f[0],
                                (long)f[1],
                                (long)f[2],
                                (long)f[3],
                                (long)f[4],
                                (long)f[5],
                                (long)f[6]);
    if (g_exec_pending) {
        g_exec_pending = 0;
    } else {
        f[0] = (unsigned long)ret;
    }
    void *next = syscall_take_switch_frame();
    if (!next) {
        posix_deliver_signal((unsigned long *)frame);
    }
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
    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] fault\n");
    oa_aspace_t old_space = process_aspace(pid);
    posix_process_cleanup(pid);
    process_exit(pid, -1);

    int next = process_next_runnable(pid);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        if (old_space) {
            aspace_destroy(old_space);
        }
        process_reap_orphans();
        void *next_frame = process_frame(next);
        posix_deliver_signal((unsigned long *)next_frame);
        bkl_unlock();
        return next_frame;
    }
    int others = process_count();
    oa_process_info_t info;
    if (process_info(pid, &info) == 0) {
        others--;
    }
    if (others == 0) {
        serial_puts("[oa] all processes exited\n");
    }
    oa_kernel_idle_release(old_space);
}

static void *smp_schedule_cpu1(void *frame) {
    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
        if (process_is_available(cur)) {
            void *cur_frame = process_frame(cur);
            posix_deliver_signal((unsigned long *)cur_frame);
            return cur_frame;
        }
    }
    int next = process_next_runnable(cur);
    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        void *next_frame = process_frame(next);
        posix_deliver_signal((unsigned long *)next_frame);
        if (!g_smp_user_sched) {
            g_smp_user_sched = 1;
            serial_puts("[oa] smp user cpu1\n");
        }
        return next_frame;
    }
    if (cur > 0) {
        oa_kernel_idle_release(0);
    }
    return frame;
}

void *irq_entry(void *frame) {
    bkl_lock();
    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    if ((mpidr & 0xFFUL) != 0) {
        unsigned int irq = intc_ack();
        if (irq < 1020) {
            if (irq == 0) {
                g_smp_ipi++;
                if (g_smp_lock_test) {
                    while (g_smp_ping > 0) {
                        spin_lock(&g_smp_lock);
                        if (g_smp_in_critical) {
                            g_smp_race = 1;
                        }
                        g_smp_in_critical = 1;
                        for (volatile unsigned long d = 0; d < 200; d++) {
                        }
                        g_smp_counter++;
                        g_smp_in_critical = 0;
                        spin_unlock(&g_smp_lock);
                        g_smp_ping--;
                    }
                }
            } else if (irq == 30) {
                g_smp_timer++;
                unsigned long freq;
                __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
                unsigned long interval = freq / 4UL;
                __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(interval));
                __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1UL));
            }
            intc_eoi(irq);
        }
        if (!g_smp_sched) {
            bkl_unlock();
            return frame;
        }
        void *next_frame = smp_schedule_cpu1(frame);
        bkl_unlock();
        return next_frame;
    }

    unsigned int irq = intc_ack();
    if (irq >= 1020) {
        bkl_unlock();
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
    if (next >= 0 && !process_is_available(next + 1)) {
        int pid = process_next_runnable(process_current());
        next = pid > 0 ? pid - 1 : -1;
    }
    if (next >= 0) {
        int pid = next + 1;
        process_set_current(pid);
        if (!g_smp_sched) {
            g_smp_sched = 1;
        }
        aspace_switch(process_aspace(pid));
        void *next_frame = process_frame(pid);
        posix_deliver_signal((unsigned long *)next_frame);
        bkl_unlock();
        return next_frame;
    }
    posix_deliver_signal((unsigned long *)frame);
    if (cur > 0 && !process_is_available(cur)) {
        oa_kernel_idle_release(0);
    }
    bkl_unlock();
    return frame;
}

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

    oa_mem_region_t regions[OA_BOOT_MAP_MAX];
    oa_mem_map_t map = oa_boot_memmap(boot, (unsigned long)__kernel_end,
                                      regions, OA_BOOT_MAP_MAX);
    if (map.count == 0 || pmm_init_map(&map) != 0) {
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

    block_selftest();

    if (process_init() != 0) {
        serial_puts("[oa] process_init failed\n");
        cpu_halt();
    }
    g_idle_space = aspace_create();
    if (!g_idle_space) {
        serial_puts("[oa] idle aspace failed\n");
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
    }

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
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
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
    aspace_switch(process_aspace(pid));
    *(volatile unsigned long *)0x48400000UL = 0x5000UL + (unsigned long)pid;
    serial_puts("[oa] processes=");
    serial_putu((unsigned long long)process_count());
    serial_putc('\n');

    if (syscall_init() != 0) {
        serial_puts("[oa] syscall_init failed\n");
        cpu_halt();
    }
    syscall_register(2, sys_pid);
    syscall_register(6, sys_ticks);
    syscall_register(55, sys_poweroff);
    syscall_register(56, sys_ps);
    if (posix_init() != 0) {
        serial_puts("[oa] posix_init failed\n");
        cpu_halt();
    }

    sched_init(g_tasks, OA_TASKS);
    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();

    if (timer_backend_init() != 0) {
        serial_puts("[oa] timer_arm_generic_init failed\n");
        cpu_halt();
    }

    exception_set_dispatch(irq_entry);
    smp_start_secondaries();
    serial_puts("[oa] timer IRQ 4 Hz, scheduling user processes\n");
    exception_irq_enable();

    cpu_halt();
}
