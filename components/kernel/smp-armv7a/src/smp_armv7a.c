/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * ARMv7-A SMP bring-up and inter-core synchronization.
 *
 * The platform boot component may provide
 *   int oa_smp_platform_start_cpu(unsigned int cpu, void *entry)
 * to release a secondary Cortex-A7 core from reset at `entry`.  If no
 * platform hook is present, the implementation falls back to an ARMv7 PSCI
 * CPU_ON call (SMC or HVC according to smp_configure()).
 */

#include "smp.h"
#include "cpu.h"
#include "mmu.h"
#include "serial.h"
#include "intc.h"
#include "exception.h"
#include "spinlock.h"

#define OA_SMP_MAX_CPUS 4
#define OA_SMP_STACK_SIZE 16384UL
#define OA_SMP_BKL_NONE 0xFFFFFFFFU

extern int oa_smp_platform_start_cpu(unsigned int cpu, void *entry)
    __attribute__((weak));
extern void oa_smp_platform_prepare(void) __attribute__((weak));

unsigned char g_stacks[OA_SMP_MAX_CPUS][OA_SMP_STACK_SIZE]
    __attribute__((used, aligned(16)));

static unsigned int g_cpus;
static unsigned int g_start_cpus;
static unsigned int g_timer_hz;
static unsigned int g_timer_irq = 30;
static unsigned int g_ipi_irq;
static unsigned int g_tlb_ipi_irq;
static unsigned int g_mpidr_shift;
static unsigned int g_psci_smc;
static unsigned long long g_counter_freq;
static void *g_vector;
static const char *g_tag;
static smp_secondary_fn g_secondary;

static volatile unsigned long g_online[OA_SMP_MAX_CPUS];
static volatile unsigned long g_cpu_ids[OA_SMP_MAX_CPUS];
static volatile unsigned long g_online_count;
static volatile unsigned long g_ipi_count;
static volatile unsigned long g_timer_count;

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
        cpu_wfi();
    }
}

static unsigned long arm_psci_cpu_on(unsigned long target, unsigned long entry,
                                     unsigned long context) {
    register unsigned long r0 asm("r0") = 0x84000003UL; /* PSCI CPU_ON */
    register unsigned long r1 asm("r1") = target;
    register unsigned long r2 asm("r2") = entry;
    register unsigned long r3 asm("r3") = context;
    if (g_psci_smc) {
        /* smc #0: encode directly so the kernel also builds without
         * +sec/+virt in -march. */
        __asm__ volatile(".word 0xe1600070"
                         : "+r"(r0)
                         : "r"(r1), "r"(r2), "r"(r3)
                         : "memory");
    } else {
        /* hvc #0 */
        __asm__ volatile(".word 0xe1400070"
                         : "+r"(r0)
                         : "r"(r1), "r"(r2), "r"(r3)
                         : "memory");
    }
    return r0;
}

int smp_system_reset(void) {
    return 0;
}

int smp_system_poweroff(void) {
    cpu_poweroff();
    return 0;
}

static void smp_timer_rearm(void) {
    unsigned long long freq = cpu_counter_freq();
    if (freq == 0) {
        freq = g_counter_freq;
    }
    unsigned int tval = (unsigned int)(freq / (g_timer_hz ? g_timer_hz : 1));
    if (tval == 0) {
        tval = 1;
    }
    if (g_timer_irq == 27) {
        __asm__ volatile("mcr p15, 0, %0, c14, c3, 0" :: "r"(tval));
        __asm__ volatile("mcr p15, 0, %0, c14, c3, 1" :: "r"(1U));
    } else {
        __asm__ volatile("mcr p15, 0, %0, c14, c2, 0" :: "r"(tval));
        __asm__ volatile("mcr p15, 0, %0, c14, c2, 1" :: "r"(1U));
    }
    cpu_barrier();
}

void smp_secondary_main(unsigned int cpu) __attribute__((noreturn));

void smp_secondary_main(unsigned int cpu) {
    if (cpu >= g_cpus) {
        smp_cpu_halt();
    }
    cpu_irq_disable();
    smp_log_cpu(cpu, " enter", 0);

    /* CNTFRQ is architecturally per-core; propagate the boot CPU frequency. */
    if (cpu_counter_freq() == 0 && g_counter_freq != 0) {
        unsigned int freq = (unsigned int)g_counter_freq;
        __asm__ volatile("mcr p15, 0, %0, c14, c0, 0" :: "r"(freq));
        __asm__ volatile("isb");
    }

    if (exception_init() != 0) {
        smp_cpu_halt();
    }
    if (g_vector) {
        __asm__ volatile("mcr p15, 0, %0, c12, c0, 0"
                         :: "r"((unsigned long)g_vector) : "memory");
        cpu_barrier();
    }
    cpu_counter_user_enable();
    smp_barrier();
    if (mmu_init(0) != 0 || mmu_enable() != 0) {
        smp_cpu_halt();
    }
    if (g_secondary) {
        g_secondary(cpu);
    }
    smp_log_cpu(cpu, " mmu ok", 0);

    intc_cpu_init();
    intc_enable(g_timer_irq);
    intc_enable(g_ipi_irq);
    if (g_tlb_ipi_irq) {
        intc_enable(g_tlb_ipi_irq);
    }
    smp_timer_rearm();
    smp_log_cpu(cpu, " gic ok", 0);

    g_cpu_ids[cpu] = (unsigned long)cpu_id();
    g_online[cpu] = 1;
    __sync_fetch_and_add(&g_online_count, 1);
    smp_barrier();
    cpu_irq_enable();
    for (;;) {
        cpu_wfi();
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

extern void oa_smp_secondary_entry(void);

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
    g_counter_freq = cpu_counter_freq();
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

int smp_start(void) {
    if (g_cpus == 0) {
        return -22;
    }
    if (g_start_cpus <= 1) {
        return 0;
    }

    unsigned long mpidr = 0;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(mpidr));
    if (oa_smp_platform_prepare) {
        oa_smp_platform_prepare();
    }
    /* Secondary cores start with MMU and caches off; publish CPU0's dirty
     * globals/page-table lines to DRAM before releasing them. */
    mmu_cache_clean_invalidate_all();
    cpu_icache_invalidate();
    for (unsigned long cpu = 1; cpu < g_start_cpus; cpu++) {
        long rc = 0;
        if (oa_smp_platform_start_cpu) {
            rc = oa_smp_platform_start_cpu((unsigned int)cpu,
                                           (void *)oa_smp_secondary_entry);
        } else {
            unsigned long field_mask = 0xFFUL << g_mpidr_shift;
            unsigned long target = (mpidr & 0x00FFFFFFUL & ~field_mask) |
                                   (cpu << g_mpidr_shift);
            rc = (long)arm_psci_cpu_on(
                target, (unsigned long)oa_smp_secondary_entry, cpu);
        }
        if (rc != 0) {
            char line[80];
            char *p = smp_put(line, g_tag);
            p = smp_put(p, " cpu_on failed ");
            p = smp_num(p, (unsigned long)rc);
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
