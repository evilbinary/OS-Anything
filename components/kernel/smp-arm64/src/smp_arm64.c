/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * AArch64 SMP bring-up and inter-core synchronization.
 */

#include "smp.h"
#include "cpu.h"
#include "mmu.h"
#include "serial.h"
#include "intc.h"
#include "spinlock.h"

#define OA_SMP_MAX_CPUS 4
#define OA_SMP_STACK_SIZE 16384UL
#define OA_SMP_BKL_NONE 0xFFFFFFFFU

static unsigned char g_stacks[OA_SMP_MAX_CPUS][OA_SMP_STACK_SIZE]
    __attribute__((used, aligned(16)));

static unsigned int g_cpus;
static unsigned int g_start_cpus;
static unsigned int g_timer_hz;
static unsigned int g_timer_irq = 30;
static unsigned int g_ipi_irq;
static unsigned int g_tlb_ipi_irq;
static unsigned int g_mpidr_shift;
static unsigned int g_psci_smc;
static void *g_vector;
static const char *g_tag;
static smp_secondary_fn g_secondary;

static volatile unsigned long g_online[OA_SMP_MAX_CPUS];
static volatile unsigned long g_cpu_ids[OA_SMP_MAX_CPUS];
static volatile unsigned long g_online_count;
static volatile unsigned long g_ipi_count;
static volatile unsigned long g_timer_count;
static volatile long g_dbg_cpu_on_rc;
static volatile unsigned long g_dbg_target;
static volatile unsigned long g_dbg_mpidr;
static volatile unsigned long g_dbg_cpu;
static volatile long g_dbg_aff_l0;
static volatile long g_dbg_aff_l1;
static volatile unsigned long g_dbg_stage[OA_SMP_MAX_CPUS];

extern unsigned long oa_smccc_smc(unsigned long a0, unsigned long a1,
                                  unsigned long a2, unsigned long a3,
                                  unsigned long a4, unsigned long a5,
                                  unsigned long a6, unsigned long a7);
extern unsigned long oa_smccc_hvc(unsigned long a0, unsigned long a1,
                                  unsigned long a2, unsigned long a3,
                                  unsigned long a4, unsigned long a5,
                                  unsigned long a6, unsigned long a7);

static spinlock_t g_test_lock = SPINLOCK_INIT;
static volatile unsigned long g_test_counter;
static volatile unsigned long g_test_race;
static volatile unsigned long g_test_ping;
static volatile unsigned long g_test_in_critical;
static volatile unsigned long g_test_active;

static spinlock_t g_bkl = SPINLOCK_INIT;
static volatile unsigned int g_bkl_owner = OA_SMP_BKL_NONE;
static volatile unsigned int g_bkl_depth;

static void smp_barrier(void) {
    cpu_barrier();
}

static char *smp_put(char *p, const char *text) {
    while (*text) {
        *p++ = *text++;
    }
    return p;
}

static char *smp_num(char *p, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        *p++ = '0';
        return p;
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (n > 0) {
        *p++ = tmp[--n];
    }
    return p;
}

static void smp_log(const char *text) {
    char line[96];
    char *p = smp_put(line, g_tag);
    p = smp_put(p, text);
    *p = 0;
    serial_puts(line);
}

static void smp_log_cpu(unsigned int cpu, const char *suffix,
                        unsigned long value) {
    char line[96];
    char *p = smp_put(line, g_tag);
    p = smp_put(p, " cpu");
    p = smp_num(p, cpu);
    p = smp_put(p, suffix);
    if (value != 0) {
        p = smp_put(p, " ");
        p = smp_num(p, value);
    }
    p = smp_put(p, "\n");
    *p = 0;
    serial_puts(line);
}

static void smp_cpu_halt(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static unsigned long psci_call(unsigned long fn, unsigned long a1,
                               unsigned long a2, unsigned long a3) {
    if (g_psci_smc) {
        return oa_smccc_smc(fn, a1, a2, a3, 0, 0, 0, 0);
    }
    return oa_smccc_hvc(fn, a1, a2, a3, 0, 0, 0, 0);
}

static unsigned long psci_cpu_on(unsigned long target, unsigned long entry,
                                 unsigned long context) {
    return psci_call(0xC4000003UL, target, entry, context);
}

static long psci_affinity_info(unsigned long target, unsigned long level) {
    return (long)psci_call(0xC4000004UL, target, level, 0);
}

int smp_system_reset(void) {
    psci_call(0x84000009UL, 0, 0, 0); /* PSCI SYSTEM_RESET */
    return 0;
}

int smp_system_poweroff(void) {
    cpu_poweroff();
    return 0;
}

static void smp_timer_rearm(void) {
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    unsigned long interval = freq / g_timer_hz;
    if (g_timer_irq == 27) {
        __asm__ volatile("msr cntv_tval_el0, %0" :: "r"(interval));
        __asm__ volatile("msr cntv_ctl_el0, %0" :: "r"(1UL));
    } else {
        __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(interval));
        __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(1UL));
    }
}

static void smp_secondary_main(unsigned long cpu) __attribute__((used));

__attribute__((naked, aligned(4096)))
static void smp_secondary_entry(unsigned long cpu) {
    __asm__ volatile(
        /* Generic ARM64 PSCI CPU_ON entry: non-secure firmware may enter at
         * EL2 or EL1; drop to EL1h before touching *_el1 registers.  x0
         * (cpu context) is preserved. */
        "mrs x9, CurrentEL\n"
        "cmp x9, #(2 << 2)\n"
        "b.ne 1f\n"
        "mov x9, #0\n"
        "msr cptr_el2, x9\n"
        "mov x9, #(1 << 31)\n"
        "msr hcr_el2, x9\n"
        "mov x9, #0x0800\n"
        "movk x9, #0x30d0, lsl #16\n"
        "msr sctlr_el1, x9\n"
        "isb\n"
        "mov x9, #0x3C5\n"
        "msr spsr_el2, x9\n"
        "adr x9, 1f\n"
        "msr elr_el2, x9\n"
        "isb\n"
        "eret\n"
        "1:\n"
        /* PSCI enters the target at EL1 with UNKNOWN SCTLR_EL1 bits.  Use the
         * same clean EL1 state as the primary startup.S (MMU/cache off,
         * PSTATE controls reset) before any C code or user copy runs. */
        "mov x9, #0x0800\n"
        "movk x9, #0x30d0, lsl #16\n"
        "msr sctlr_el1, x9\n"
        "isb\n"
        "msr spsel, #1\n"
        "adrp x1, g_stacks\n"
        "add x1, x1, :lo12:g_stacks\n"
        "lsl x2, x0, #14\n"
        "add x1, x1, x2\n"
        "add x1, x1, #16384\n"
        "mov sp, x1\n"
        "b smp_secondary_main\n");
}

static void smp_secondary_main(unsigned long cpu) {
    if (cpu >= g_cpus) {
        smp_cpu_halt();
    }
    g_dbg_stage[cpu] = 1;
    __asm__ volatile("msr daifset, #0xf");
    {
        unsigned long actlr;
        __asm__ volatile("mrs %0, actlr_el1" : "=r"(actlr));
        actlr |= (1UL << 6);
        __asm__ volatile("msr actlr_el1, %0\nisb" :: "r"(actlr) : "memory");
    }
    __asm__ volatile("mov x9, #(3 << 20); msr cpacr_el1, x9; isb"
                     ::: "x9", "memory");
    __asm__ volatile("msr vbar_el1, %0" :: "r"((unsigned long)g_vector));
    /* Allow EL0 counters on this core too (CNTKCTL_EL1 is per-CPU). */
    cpu_counter_user_enable();
    smp_barrier();
    __asm__ volatile("dsb sy\nic iallu\ntlbi vmalle1\ndsb sy\nisb"
                     ::: "memory");
    if (mmu_init(0) != 0 || mmu_enable() != 0) {
        smp_cpu_halt();
    }
    smp_log(" mmu ok\n");
    g_dbg_stage[cpu] = 2;
    if (g_secondary) {
        g_secondary((unsigned int)cpu);
    }
    g_dbg_stage[cpu] = 3;

    intc_cpu_init();
    intc_enable(g_timer_irq);
    intc_enable(g_ipi_irq);
    if (g_tlb_ipi_irq) {
        intc_enable(g_tlb_ipi_irq);
    }
    smp_timer_rearm();
    smp_log(" gic ok\n");
    g_dbg_stage[cpu] = 4;

    g_cpu_ids[cpu] = (unsigned long)cpu_id();
    g_online[cpu] = 1;
    g_dbg_stage[cpu] = 4;
    __sync_fetch_and_add(&g_online_count, 1);
    smp_barrier();
    __asm__ volatile("msr daifclr, #2" ::: "memory");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static int wait_until(volatile unsigned long *value, unsigned long want,
                      int greater) {
    for (volatile unsigned long spin = 0; spin < 200000000UL; spin++) {
        unsigned long current = *value;
        if (greater ? current > want : current >= want) {
            return 0;
        }
    }
    return -1;
}

int smp_configure(unsigned int timer_irq, unsigned int mpidr_shift,
                  unsigned int psci_smc) {
    if (timer_irq >= 1020 || mpidr_shift > 24 || psci_smc > 1) {
        return -22;
    }
    if (timer_irq) {
        g_timer_irq = timer_irq;
    }
    g_mpidr_shift = mpidr_shift;
    g_psci_smc = psci_smc;
    cpu_psci_set_smc(psci_smc);
    return 0;
}

int smp_init(unsigned int cpus, unsigned int start_cpus, void *vector,
             unsigned int timer_hz, unsigned int ipi_irq,
             unsigned int tlb_ipi_irq, const char *tag,
             smp_secondary_fn secondary) {
    if (cpus == 0 || cpus > OA_SMP_MAX_CPUS || start_cpus == 0 ||
        start_cpus > cpus || !vector || timer_hz == 0 || ipi_irq >= 1020 ||
        (tlb_ipi_irq && tlb_ipi_irq >= 1020) || !tag) {
        return -22;
    }
    if (g_cpus != 0) {
        if (g_cpus != cpus || g_start_cpus != start_cpus ||
            g_vector != vector || g_timer_hz != timer_hz ||
            g_ipi_irq != ipi_irq || g_tlb_ipi_irq != tlb_ipi_irq ||
            g_tag != tag || g_secondary != secondary) {
            return -16;
        }
        return 0;
    }
    g_cpus = cpus;
    g_start_cpus = start_cpus;
    g_timer_hz = timer_hz;
    g_ipi_irq = ipi_irq;
    g_tlb_ipi_irq = tlb_ipi_irq;
    g_vector = vector;
    g_tag = tag;
    g_secondary = secondary;
    for (unsigned int cpu = 0; cpu < OA_SMP_MAX_CPUS; cpu++) {
        g_online[cpu] = 0;
        g_cpu_ids[cpu] = 0;
    }
    g_online[0] = 1;
    g_online_count = 1;
    g_ipi_count = 0;
    g_timer_count = 0;
    return 0;
}

extern void oa_smp_platform_prepare(void) __attribute__((weak));

int smp_start(void) {
    if (g_cpus == 0) {
        return -22;
    }
    if (g_start_cpus <= 1) {
        return 0;
    }

    unsigned long mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    g_dbg_mpidr = mpidr;
    {
        unsigned long actlr;
        __asm__ volatile("mrs %0, actlr_el1" : "=r"(actlr));
        actlr |= (1UL << 6);
        __asm__ volatile("msr actlr_el1, %0\nisb" :: "r"(actlr) : "memory");
    }
    {
        unsigned long field_mask = 0xFFUL << g_mpidr_shift;
        unsigned long target1 = (mpidr & 0x00FFFFFFUL & ~field_mask) |
                                (1UL << g_mpidr_shift);
        g_dbg_aff_l0 = psci_affinity_info(target1, 0);
        g_dbg_aff_l1 = psci_affinity_info(target1, 1);
    }
    /* Optional platform hook: publish cache/power state before CPU_ON. */
    if (oa_smp_platform_prepare) {
        oa_smp_platform_prepare();
    }
    cpu_icache_invalidate();
    for (unsigned long cpu = 1; cpu < g_start_cpus; cpu++) {
        unsigned long field_mask = 0xFFUL << g_mpidr_shift;
        unsigned long target = (mpidr & 0x00FFFFFFUL & ~field_mask) |
                               (cpu << g_mpidr_shift);
        g_dbg_target = target;
        g_dbg_cpu = cpu;
        unsigned long rc =
            psci_cpu_on(target, (unsigned long)&smp_secondary_entry, cpu);
        g_dbg_cpu_on_rc = (long)rc;
        if (rc != 0 && (long)rc != -5) {
            char line[80];
            char *p = smp_put(line, g_tag);
            p = smp_put(p, " cpu_on failed ");
            p = smp_num(p, rc);
            p = smp_put(p, "\n");
            *p = 0;
            serial_puts(line);
            g_online_count = 1;
            return -1;
        }
    }

    if (wait_until(&g_online_count, g_start_cpus, 0) != 0) {
        smp_log(" cpu1 timeout\n");
        g_online_count = 1;
        return -1;
    }
    for (unsigned int cpu = 1; cpu < g_start_cpus; cpu++) {
        smp_log_cpu(cpu, " ready", 0);
        smp_log_cpu(cpu, " id", (unsigned long)g_cpu_ids[cpu]);
    }
    if (g_tlb_ipi_irq) {
        intc_enable(g_tlb_ipi_irq);
    }
    return 0;
}

int smp_handle_irq(unsigned int irq) {
    if (irq == g_ipi_irq) {
        g_ipi_count++;
        if (g_test_active) {
            while (g_test_ping > 0) {
                spin_lock(&g_test_lock);
                if (g_test_in_critical) {
                    g_test_race = 1;
                }
                g_test_in_critical = 1;
                for (volatile unsigned long d = 0; d < 200; d++) {
                }
                g_test_counter++;
                g_test_in_critical = 0;
                spin_unlock(&g_test_lock);
                g_test_ping--;
            }
        }
        return 1;
    }
    if (irq == g_timer_irq) {
        g_timer_count++;
        smp_timer_rearm();
        return 1;
    }
    return 0;
}

int smp_selftest(unsigned int mask) {
    if (g_cpus == 0) {
        return -22;
    }
    if (mask == 0) {
        return 0;
    }
    if (g_start_cpus <= 1) {
        return 0;
    }
    if (g_online_count < g_start_cpus) {
        return -22;
    }

    intc_enable(g_ipi_irq);
    if ((mask & SMP_SELFTEST_IPI) != 0) {
        unsigned long ipi_before = g_ipi_count;
        intc_send_ipi(1, g_ipi_irq);
        if (wait_until(&g_ipi_count, ipi_before, 1) != 0) {
            serial_puts(g_tag);
            serial_puts(" ipi timeout\n");
            return -1;
        }
        serial_puts(g_tag);
        serial_puts(" ipi ok\n");
    }
    if ((mask & SMP_SELFTEST_TIMER) != 0) {
        unsigned long timer_before = g_timer_count;
        if (wait_until(&g_timer_count, timer_before, 1) != 0) {
            serial_puts(g_tag);
            serial_puts(" timer timeout\n");
            return -1;
        }
        serial_puts(g_tag);
        serial_puts(" timer ok\n");
    }
    if ((mask & SMP_SELFTEST_LOCK) != 0) {
        g_test_counter = 0;
        g_test_race = 0;
        g_test_in_critical = 0;
        g_test_ping = 1000;
        g_test_active = 1;
        intc_send_ipi(1, g_ipi_irq);
        for (unsigned long i = 0; i < 1000; i++) {
            spin_lock(&g_test_lock);
            if (g_test_in_critical) {
                g_test_race = 1;
            }
            g_test_in_critical = 1;
            for (volatile unsigned long d = 0; d < 200; d++) {
            }
            g_test_counter++;
            g_test_in_critical = 0;
            spin_unlock(&g_test_lock);
        }
        for (volatile unsigned long spin = 0; spin < 400000000UL; spin++) {
            if (g_test_ping == 0) {
                break;
            }
        }
        g_test_active = 0;
        if (g_test_ping == 0 && g_test_counter == 2000 && !g_test_race) {
            serial_puts(g_tag);
            serial_puts(" lock ok\n");
        } else {
            serial_puts(g_tag);
            serial_puts(" lock failed counter=");
            serial_putu(g_test_counter);
            serial_puts(" race=");
            serial_putu(g_test_race);
            serial_puts("\n");
            return -1;
        }
    }
    return 0;
}

int smp_cpu_online(unsigned int cpu) {
    return cpu < g_cpus && g_online[cpu] != 0;
}

unsigned int smp_online_count(void) {
    return (unsigned int)g_online_count;
}

long smp_debug(int which) {
    switch (which) {
    case 0: return (long)g_online_count;
    case 1: return (long)g_start_cpus;
    case 2: return g_dbg_cpu_on_rc;
    case 3: return (long)g_dbg_target;
    case 4: return (long)g_dbg_mpidr;
    case 5: return (long)g_dbg_cpu;
    case 6: return g_dbg_aff_l0;
    case 7: return g_dbg_aff_l1;
    case 8: return (long)g_cpu_ids[1];
    case 9: return (long)g_online[1];
    case 10: return (long)g_dbg_stage[1];
    case 11: return (long)g_dbg_stage[2];
    case 12: return (long)g_dbg_stage[3];
    default: return -1;
    }
}

void smp_lock(void) {
    unsigned int cpu = (unsigned int)cpu_id();
    if (g_bkl_owner == cpu) {
        g_bkl_depth++;
        return;
    }
    spin_lock(&g_bkl);
    g_bkl_owner = cpu;
    g_bkl_depth = 1;
}

void smp_unlock(void) {
    unsigned int cpu = (unsigned int)cpu_id();
    if (g_bkl_owner != cpu || g_bkl_depth == 0) {
        return;
    }
    if (--g_bkl_depth != 0) {
        return;
    }
    g_bkl_owner = OA_SMP_BKL_NONE;
    spin_unlock(&g_bkl);
}

void smp_unlock_all(void) {
    unsigned int cpu = (unsigned int)cpu_id();
    if (g_bkl_owner == cpu && g_bkl_depth != 0) {
        g_bkl_depth = 0;
        g_bkl_owner = OA_SMP_BKL_NONE;
        spin_unlock(&g_bkl);
    }
}
