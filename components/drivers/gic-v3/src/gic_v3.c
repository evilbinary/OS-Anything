/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Minimal single-core GICv3 driver for RK3568 Z96A.
 * GICD: 0xfd400000, GICR: 0xfd460000 (4 x 128 KiB frames).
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
#define GICD_ISENABLER(n)  (0x0100 + 4 * (n))
#define GICD_ICENABLER(n)  (0x0180 + 4 * (n))
#define GICD_IPRIORITYR    0x0400
#define GICD_IROUTER(n)    (0x6000 + 8 * ((n) - 32))

#define GICR_CTLR          0x0000
#define GICR_TYPER         0x0008
#define GICR_WAKER         0x0014
#define GICR_SGI_OFFSET    0x10000
#define GICR_IGROUPR0      0x0080
#define GICR_ISENABLER0    0x0100
#define GICR_ICENABLER0    0x0180
#define GICR_IPRIORITYR    0x0400

#define GICR_WAKER_PROCESSOR_SLEEP (1u << 1)
#define GICR_WAKER_CHILDREN_ASLEEP (1u << 2)

static volatile unsigned char *const gicd = (volatile unsigned char *)GICD_BASE;
static volatile unsigned char *const gicr = (volatile unsigned char *)GICR_BASE;
static volatile unsigned char *g_gicr_rd;
static volatile unsigned char *g_gicr_sgi;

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

static void pick_redistributor(void) {
    unsigned int want = mpidr_affinity(mpidr_value());
    volatile unsigned char *rd = gicr;
    for (int i = 0; i < 16; i++) {
        unsigned long long typer = rd64(rd, GICR_TYPER);
        unsigned int aff = (unsigned int)(typer >> 32);
        if (aff == want) {
            break;
        }
        if (typer & (1ULL << 4)) {
            break;
        }
        rd += 0x20000;
    }
    g_gicr_rd = rd;
    g_gicr_sgi = rd + GICR_SGI_OFFSET;
}

static void redistributor_wake(void) {
    unsigned int waker = rd32(g_gicr_rd, GICR_WAKER);
    waker &= ~GICR_WAKER_PROCESSOR_SLEEP;
    wr32(g_gicr_rd, GICR_WAKER, waker);
    cpu_barrier();
    for (int i = 0; i < 100000; i++) {
        if ((rd32(g_gicr_rd, GICR_WAKER) & GICR_WAKER_CHILDREN_ASLEEP) == 0) {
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
    pick_redistributor();
    redistributor_wake();
    wr32(g_gicr_sgi, GICR_IGROUPR0, 0xFFFFFFFFu);
    cpu_barrier();
    cpu_interface_init();
    return 0;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    if (irq > 15 || cpu >= 8) {
        return -22;
    }
    unsigned long long sgi = ((unsigned long long)(irq & 0xF) << 24) |
                             (1ULL << (cpu & 0xF));
    __asm__ volatile("msr icc_sgi1r_el1, %0" :: "r"(sgi));
    cpu_barrier();
    return 0;
}

static int g_intc_ready;

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    (void)gicd_base;
    (void)gicc_base;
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
    for (unsigned int n = 1; n < lines; n++) {
        wr32(gicd, GICD_IGROUPR(n), 0xFFFFFFFFu);
    }

    /* ARE_NS + EnableGrp1NS */
    wr32(gicd, GICD_CTLR, (1u << 1) | (1u << 4));
    if (wait_rwp(gicd) != 0) {
        return -1;
    }

    pick_redistributor();
    redistributor_wake();
    wr32(g_gicr_sgi, GICR_IGROUPR0, 0xFFFFFFFFu);
    cpu_barrier();
    cpu_interface_init();
    g_intc_ready = 1;
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq >= 1020) {
        return -22;
    }
    if (irq < 32) {
        *(volatile unsigned char *)(g_gicr_sgi + GICR_IPRIORITYR + irq) = 0xA0;
        wr32(g_gicr_sgi, GICR_ISENABLER0, 1u << irq);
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
        wr32(g_gicr_sgi, GICR_ICENABLER0, 1u << irq);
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
    __asm__ volatile("msr icc_eoir1_el1, %0" :: "r"((unsigned long)irq));
    __asm__ volatile("msr icc_dir_el1, %0" :: "r"((unsigned long)irq));
    __asm__ volatile("isb");
}
