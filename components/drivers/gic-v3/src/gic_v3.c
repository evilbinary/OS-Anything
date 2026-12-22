/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * GICv3 distributor + redistributor + ICC system-register CPU interface.
 *
 * The base addresses are supplied through intc_init_with_base(gicd_base,
 * gicc_base): for GICv3 the second argument is the redistributor base
 * (boot_info.gicc_base).  Defaults keep the legacy RK3568 layout working.
 * Redistributors are selected per call from MPIDR affinity, so systems that
 * encode the core number in Aff1 (SC8280XP / DynamIQ) and systems using Aff0
 * (QEMU virt / RK3568) both select the right frame without shared per-core
 * state.
 */

#include "intc.h"
#include "cpu.h"

#ifndef GICD_BASE
#define GICD_BASE 0xFD400000UL
#endif
#ifndef GICR_BASE
#define GICR_BASE 0xFD460000UL
#endif

#define GICD_CTLR          0x0000
#define GICD_TYPER         0x0004
#define GICD_IGROUPR(n)    (0x0080 + 4 * (n))
#define GICD_IGRPMODR(n)   (0x0D00 + 4 * (n))
#define GICD_ISENABLER(n)  (0x0100 + 4 * (n))
#define GICD_ICENABLER(n)  (0x0180 + 4 * (n))
#define GICD_ICPENDR(n)    (0x0280 + 4 * (n))
#define GICD_IPRIORITYR    0x0400
#define GICD_IROUTER(n)    (0x6000 + 8 * ((n) - 32))

#define GICR_CTLR          0x0000
#define GICR_TYPER         0x0008
#define GICR_WAKER         0x0014
#define GICR_SGI_OFFSET    0x10000
#define GICR_IGROUPR0      0x0080
#define GICR_ISENABLER0    0x0100
#define GICR_ICENABLER0    0x0180
#define GICR_ICPENDR0      0x0280
#define GICR_IPRIORITYR    0x0400
#define GICR_IGRPMODR0     0x0D00

#define GICR_WAKER_PROCESSOR_SLEEP (1u << 1)
#define GICR_WAKER_CHILDREN_ASLEEP (1u << 2)
#define GICR_TYPER_LAST (1ULL << 4)

#define GIC_MAX_REDISTRIBUTORS 16

static volatile unsigned char *gicd =
    (volatile unsigned char *)GICD_BASE;
static volatile unsigned char *gicr =
    (volatile unsigned char *)GICR_BASE;
static int g_intc_ready;

static unsigned int rd32(volatile unsigned char *base, unsigned int off) {
    return *(volatile unsigned int *)(base + off);
}

static void wr32(volatile unsigned char *base, unsigned int off, unsigned int v) {
    *(volatile unsigned int *)(base + off) = v;
}

static unsigned long long rd64(volatile unsigned char *base, unsigned int off) {
    return *(volatile unsigned long long *)(base + off);
}

static void wr64(volatile unsigned char *base, unsigned int off,
                 unsigned long long v) {
    *(volatile unsigned long long *)(base + off) = v;
}

static int wait_rwp(volatile unsigned char *base) {
    for (int i = 0; i < 100000; i++) {
        if ((rd32(base, GICD_CTLR) & (1u << 31)) == 0) {
            return 0;
        }
    }
    return -1;
}

static unsigned long long mpidr_value(void) {
    unsigned long long v;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(v));
    return v;
}

static unsigned int mpidr_affinity(unsigned long long mpidr) {
    unsigned int aff0 = (unsigned int)(mpidr & 0xFF);
    unsigned int aff1 = (unsigned int)((mpidr >> 8) & 0xFF);
    unsigned int aff2 = (unsigned int)((mpidr >> 16) & 0xFF);
    unsigned int aff3 = (unsigned int)((mpidr >> 32) & 0xFF);
    return (aff3 << 24) | (aff2 << 16) | (aff1 << 8) | aff0;
}

static unsigned int affinity_logical_id(unsigned int aff) {
    unsigned int aff0 = aff & 0xFFu;
    unsigned int aff1 = (aff >> 8) & 0xFFu;
    return (aff0 == 0 && aff1 != 0) ? aff1 : aff0;
}

static volatile unsigned char *pick_redistributor(
    unsigned long long mpidr, volatile unsigned char **sgi_out) {
    unsigned int want = mpidr_affinity(mpidr);
    volatile unsigned char *rd = gicr;
    for (int i = 0; i < GIC_MAX_REDISTRIBUTORS; i++) {
        unsigned long long typer = rd64(rd, GICR_TYPER);
        if ((unsigned int)(typer >> 32) == want) {
            break;
        }
        if (typer & GICR_TYPER_LAST) {
            break;
        }
        rd += 0x20000;
    }
    if (sgi_out) {
        *sgi_out = rd + GICR_SGI_OFFSET;
    }
    return rd;
}

static void redistributor_wake(volatile unsigned char *rd) {
    unsigned int waker = rd32(rd, GICR_WAKER);
    waker &= ~GICR_WAKER_PROCESSOR_SLEEP;
    wr32(rd, GICR_WAKER, waker);
    cpu_barrier();
    for (int i = 0; i < 100000; i++) {
        if ((rd32(rd, GICR_WAKER) & GICR_WAKER_CHILDREN_ASLEEP) == 0) {
            break;
        }
    }
}

static void cpu_interface_init(void) {
    unsigned long sre = (1UL << 0) | (1UL << 3) | (1UL << 4);
    __asm__ volatile("msr icc_sre_el1, %0" :: "r"(sre));
    __asm__ volatile("isb");
    __asm__ volatile("msr icc_pmr_el1, %0" :: "r"(0xFFUL));
    __asm__ volatile("msr icc_bpr1_el1, %0" :: "r"(0UL));
    __asm__ volatile("msr icc_ctlr_el1, %0" :: "r"(0UL));
    __asm__ volatile("isb");
    __asm__ volatile("msr icc_igrpen1_el1, %0" :: "r"(1UL));
    __asm__ volatile("isb");
}

int intc_cpu_init(void) {
    volatile unsigned char *sgi = 0;
    volatile unsigned char *rd = pick_redistributor(mpidr_value(), &sgi);
    redistributor_wake(rd);
    wr32(sgi, GICR_ICENABLER0, 0xFFFFFFFFu);
    wr32(sgi, GICR_ICPENDR0, 0xFFFFFFFFu);
    wr32(sgi, GICR_IGROUPR0, 0xFFFFFFFFu);
    wr32(sgi, GICR_IGRPMODR0, 0u);
    cpu_barrier();
    cpu_interface_init();
    return 0;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    if (irq > 15) {
        return -22;
    }
    unsigned long long sgi = 0;
    int found = 0;
    volatile unsigned char *rd = gicr;
    for (int i = 0; i < GIC_MAX_REDISTRIBUTORS; i++) {
        unsigned long long typer = rd64(rd, GICR_TYPER);
        unsigned int aff = (unsigned int)(typer >> 32);
        if (affinity_logical_id(aff) == cpu) {
            unsigned int aff0 = aff & 0xFFu;
            unsigned int aff1 = (aff >> 8) & 0xFFu;
            unsigned int aff2 = (aff >> 16) & 0xFFu;
            unsigned int aff3 = (aff >> 24) & 0xFFu;
            sgi = ((unsigned long long)(irq & 0xFu) << 24) |
                  ((unsigned long long)aff1 << 16) |
                  ((unsigned long long)aff2 << 32) |
                  ((unsigned long long)aff3 << 48) |
                  (1ULL << aff0);
            found = 1;
            break;
        }
        if (typer & GICR_TYPER_LAST) {
            break;
        }
        rd += 0x20000;
    }
    if (!found) {
        if (cpu >= 8) {
            return -22;
        }
        sgi = ((unsigned long long)(irq & 0xF) << 24) |
              (1ULL << cpu);
    }
    __asm__ volatile("dsb ishst" ::: "memory");
    __asm__ volatile("msr icc_sgi1r_el1, %0" :: "r"(sgi));
    __asm__ volatile("isb" ::: "memory");
    return 0;
}

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    if (gicd_base) {
        gicd = (volatile unsigned char *)gicd_base;
    }
    if (gicc_base) {
        gicr = (volatile unsigned char *)gicc_base;
    }
    g_intc_ready = 0;
    return intc_init();
}

int intc_init(void) {
    if (g_intc_ready) {
        return 0;
    }

    wr32(gicd, GICD_CTLR, 0);
    if (wait_rwp(gicd) != 0) {
        return -1;
    }

    unsigned int typer = rd32(gicd, GICD_TYPER);
    unsigned int lines = (typer & 0x1Fu) + 1;
    /* Drop firmware SPI enable/pending state (BS-kept metal boot). */
    for (unsigned int n = 0; n < lines; n++) {
        wr32(gicd, GICD_ICENABLER(n), 0xFFFFFFFFu);
        wr32(gicd, GICD_ICPENDR(n), 0xFFFFFFFFu);
    }
    for (unsigned int n = 1; n < lines; n++) {
        wr32(gicd, GICD_IGROUPR(n), 0xFFFFFFFFu);
        wr32(gicd, GICD_IGRPMODR(n), 0u);
    }

    /* ARE_NS + EnableGrp1NS, matching the ICC_IAR1/EOIR1 CPU interface. */
    wr32(gicd, GICD_CTLR, (1u << 1) | (1u << 4));
    if (wait_rwp(gicd) != 0) {
        return -1;
    }

    if (intc_cpu_init() != 0) {
        return -1;
    }
    g_intc_ready = 1;
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq >= 1020) {
        return -22;
    }
    if (irq < 32) {
        volatile unsigned char *sgi = 0;
        pick_redistributor(mpidr_value(), &sgi);
        *(volatile unsigned char *)(sgi + GICR_IPRIORITYR + irq) = 0xA0;
        wr32(sgi, GICR_ISENABLER0, 1u << irq);
    } else {
        *(volatile unsigned char *)(gicd + GICD_IPRIORITYR + irq) = 0xA0;
        wr64(gicd, GICD_IROUTER(irq), 0);
        wr32(gicd, GICD_ISENABLER(irq / 32), 1u << (irq & 31));
    }
    cpu_barrier();
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq >= 1020) {
        return -22;
    }
    if (irq < 32) {
        volatile unsigned char *sgi = 0;
        pick_redistributor(mpidr_value(), &sgi);
        wr32(sgi, GICR_ICENABLER0, 1u << irq);
    } else {
        wr32(gicd, GICD_ICENABLER(irq / 32), 1u << (irq & 31));
    }
    cpu_barrier();
    return 0;
}

unsigned int intc_ack(void) {
    unsigned long iar;
    __asm__ volatile("mrs %0, icc_iar1_el1" : "=r"(iar));
    return (unsigned int)(iar & 0x3FFu);
}

void intc_eoi(unsigned int irq) {
    if (irq >= 1020) {
        return;
    }
    /* ICC_CTLR_EL1.EOImode == 0: EOIR1 performs both priority drop and
     * deactivation; writing ICC_DIR_EL1 is not used in this mode. */
    __asm__ volatile("msr icc_eoir1_el1, %0" :: "r"((unsigned long)irq));
    __asm__ volatile("isb" ::: "memory");
}
