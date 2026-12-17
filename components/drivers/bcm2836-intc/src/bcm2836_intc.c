/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU raspi2b interrupt controller.
 *
 * IRQ numbering:
 *   0        ARMv7-A virtual timer (CNTVIRQ) via BCM2836 CORE0_IRQ_SOURCE
 *   32..63   BCM2835 legacy GPU PENDING1 bits 0..31
 *   64..95   BCM2835 legacy GPU PENDING2 bits 0..31
 *   1023     spurious
 */

#include "intc.h"
#include "cpu.h"

#define LOCAL_BASE_DEFAULT 0x40000000UL
#define LEGACY_BASE_DEFAULT 0x3F00B200UL

#define CORE0_TIMER_IRQCNTL 0x40U
#define CORE0_IRQ_SOURCE 0x60U
#define LOCAL_CNTVIRQ (1U << 3)
#define LOCAL_GPUIRQ (1U << 8)

#define IRQ_PENDING1 0x04U
#define IRQ_PENDING2 0x08U
#define IRQ_ENABLE1 0x10U
#define IRQ_ENABLE2 0x14U
#define IRQ_DISABLE1 0x1CU
#define IRQ_DISABLE2 0x20U

#define IRQ_CNTV 0U
#define IRQ_PENDING1_BASE 32U
#define IRQ_PENDING2_BASE 64U
#define IRQ_SPURIOUS 1023U

static unsigned long g_local_base = LOCAL_BASE_DEFAULT;
static unsigned long g_legacy_base = LEGACY_BASE_DEFAULT;
static int g_ready;

static inline unsigned int local_rd(unsigned int off) {
    return *(volatile unsigned int *)(g_local_base + off);
}

static inline void local_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(g_local_base + off) = value;
}

static inline unsigned int legacy_rd(unsigned int off) {
    return *(volatile unsigned int *)(g_legacy_base + off);
}

static inline void legacy_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(g_legacy_base + off) = value;
}

int intc_init_with_base(unsigned long local_base, unsigned long legacy_base) {
    if (local_base) {
        g_local_base = local_base;
    }
    if (legacy_base) {
        g_legacy_base = legacy_base;
    }
    g_ready = 0;
    return intc_init();
}

int intc_init(void) {
    if (g_ready) {
        return 0;
    }
    legacy_wr(IRQ_DISABLE1, 0xFFFFFFFFU);
    legacy_wr(IRQ_DISABLE2, 0xFFFFFFFFU);
    local_wr(CORE0_TIMER_IRQCNTL + 4U * cpu_id(), 0);
    cpu_barrier();
    g_ready = 1;
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq == IRQ_CNTV) {
        unsigned int off = CORE0_TIMER_IRQCNTL + 4U * cpu_id();
        local_wr(off, local_rd(off) | LOCAL_CNTVIRQ);
        cpu_barrier();
        return 0;
    }
    if (irq >= IRQ_PENDING1_BASE && irq < IRQ_PENDING1_BASE + 32U) {
        legacy_wr(IRQ_ENABLE1, 1U << (irq - IRQ_PENDING1_BASE));
        cpu_barrier();
        return 0;
    }
    if (irq >= IRQ_PENDING2_BASE && irq < IRQ_PENDING2_BASE + 32U) {
        legacy_wr(IRQ_ENABLE2, 1U << (irq - IRQ_PENDING2_BASE));
        cpu_barrier();
        return 0;
    }
    return -22;
}

int intc_disable(unsigned int irq) {
    if (irq == IRQ_CNTV) {
        unsigned int off = CORE0_TIMER_IRQCNTL + 4U * cpu_id();
        local_wr(off, local_rd(off) & ~LOCAL_CNTVIRQ);
        cpu_barrier();
        return 0;
    }
    if (irq >= IRQ_PENDING1_BASE && irq < IRQ_PENDING1_BASE + 32U) {
        legacy_wr(IRQ_DISABLE1, 1U << (irq - IRQ_PENDING1_BASE));
        cpu_barrier();
        return 0;
    }
    if (irq >= IRQ_PENDING2_BASE && irq < IRQ_PENDING2_BASE + 32U) {
        legacy_wr(IRQ_DISABLE2, 1U << (irq - IRQ_PENDING2_BASE));
        cpu_barrier();
        return 0;
    }
    return -22;
}

unsigned int intc_ack(void) {
    unsigned int src = local_rd(CORE0_IRQ_SOURCE);
    if (src & LOCAL_CNTVIRQ) {
        return IRQ_CNTV;
    }
    if (src & LOCAL_GPUIRQ) {
        unsigned int p1 = legacy_rd(IRQ_PENDING1);
        for (unsigned int i = 0; i < 32U; i++) {
            if (p1 & (1U << i)) {
                return IRQ_PENDING1_BASE + i;
            }
        }
        unsigned int p2 = legacy_rd(IRQ_PENDING2);
        for (unsigned int i = 0; i < 32U; i++) {
            if (p2 & (1U << i)) {
                return IRQ_PENDING2_BASE + i;
            }
        }
    }
    return IRQ_SPURIOUS;
}

void intc_eoi(unsigned int irq) {
    (void)irq;
    cpu_barrier();
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}
