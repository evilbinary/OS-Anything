/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU RISC-V virt interrupt controller.
 * IRQ 0      : S-mode timer interrupt (SBI TIME / scause code 5)
 * IRQ 32..   : PLIC external interrupt (scause code 9), source = irq - 32
 * IRQ 1023   : spurious
 */

#include "intc.h"
#include "cpu.h"

#define PLIC_BASE_DEFAULT 0x0c000000UL
#define PLIC_PRIORITY 0x000000UL
#define PLIC_ENABLE_BASE 0x002000UL
#define PLIC_THRESHOLD 0x200000UL
#define PLIC_CLAIM 0x200004UL

#define IRQ_TIMER 0U
#define IRQ_EXTERNAL_BASE 32U
#define IRQ_SPURIOUS 1023U

#define SIE_STIE (1UL << 5)
#define SCAUSE_INTERRUPT (1UL << 63)
#define SCAUSE_CODE_MASK 0xffUL

static unsigned long g_plic_base = PLIC_BASE_DEFAULT;
static int g_ready;

static inline unsigned int plic_rd(unsigned int off) {
    return *(volatile unsigned int *)(g_plic_base + off);
}

static inline void plic_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(g_plic_base + off) = value;
}

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    if (gicd_base) {
        g_plic_base = gicd_base;
    }
    (void)gicc_base;
    g_ready = 0;
    return intc_init();
}

int intc_init(void) {
    if (g_ready) {
        return 0;
    }
    __asm__ volatile("csrw sie, zero" ::: "memory");
    if (g_plic_base) {
        plic_wr(PLIC_THRESHOLD, 0);
    }
    cpu_barrier();
    g_ready = 1;
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq == IRQ_TIMER) {
        unsigned long bit = SIE_STIE;
        __asm__ volatile("csrs sie, %0" :: "r"(bit) : "memory");
        return 0;
    }
    if (irq >= IRQ_EXTERNAL_BASE && irq < IRQ_SPURIOUS && g_plic_base) {
        unsigned int source = irq - IRQ_EXTERNAL_BASE;
        if (source == 0 || source > 1023) {
            return -22;
        }
        plic_wr(PLIC_PRIORITY + source * 4U, 1);
        unsigned int word = source / 32U;
        unsigned int bit = 1U << (source % 32U);
        unsigned int off = PLIC_ENABLE_BASE + word * 4U;
        plic_wr(off, plic_rd(off) | bit);
        cpu_barrier();
        return 0;
    }
    return -22;
}

int intc_disable(unsigned int irq) {
    if (irq == IRQ_TIMER) {
        unsigned long bit = SIE_STIE;
        __asm__ volatile("csrc sie, %0" :: "r"(bit) : "memory");
        return 0;
    }
    if (irq >= IRQ_EXTERNAL_BASE && irq < IRQ_SPURIOUS && g_plic_base) {
        unsigned int source = irq - IRQ_EXTERNAL_BASE;
        if (source == 0 || source > 1023) {
            return -22;
        }
        unsigned int word = source / 32U;
        unsigned int bit = 1U << (source % 32U);
        unsigned int off = PLIC_ENABLE_BASE + word * 4U;
        plic_wr(off, plic_rd(off) & ~bit);
        cpu_barrier();
        return 0;
    }
    return -22;
}

unsigned int intc_ack(void) {
    unsigned long scause;
    __asm__ volatile("csrr %0, scause" : "=r"(scause));
    if ((scause & SCAUSE_INTERRUPT) == 0) {
        return IRQ_SPURIOUS;
    }
    unsigned long code = scause & SCAUSE_CODE_MASK;
    if (code == 5UL) {
        return IRQ_TIMER;
    }
    if (code == 9UL && g_plic_base) {
        unsigned int source = plic_rd(PLIC_CLAIM);
        if (source != 0) {
            return IRQ_EXTERNAL_BASE + source;
        }
    }
    return IRQ_SPURIOUS;
}

void intc_eoi(unsigned int irq) {
    if (irq >= IRQ_EXTERNAL_BASE && irq < IRQ_SPURIOUS && g_plic_base) {
        unsigned int source = irq - IRQ_EXTERNAL_BASE;
        if (source != 0) {
            plic_wr(PLIC_CLAIM, source);
        }
    }
    cpu_barrier();
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}
