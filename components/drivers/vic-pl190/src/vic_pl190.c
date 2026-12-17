/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARM PrimeCell PL190 VIC (QEMU Versatile/PB).
 */

#include "intc.h"
#include "cpu.h"

#define VIC_BASE_DEFAULT 0x10140000UL
#define VIC_IRQ_STATUS 0x000U
#define VIC_INT_SELECT 0x00CU
#define VIC_INT_ENABLE 0x010U
#define VIC_INT_EN_CLEAR 0x014U
#define VIC_SOFT_INT 0x018U
#define VIC_SOFT_INT_CLEAR 0x01CU
#define VIC_VECT_ADDR 0x024U

static unsigned long g_base = VIC_BASE_DEFAULT;

static inline unsigned int vic_rd(unsigned int offset) {
    return *(volatile unsigned int *)(g_base + offset);
}

static inline void vic_wr(unsigned int offset, unsigned int value) {
    *(volatile unsigned int *)(g_base + offset) = value;
}

int intc_init(void) {
    vic_wr(VIC_INT_SELECT, 0);
    vic_wr(VIC_INT_EN_CLEAR, 0xFFFFFFFFu);
    vic_wr(VIC_SOFT_INT_CLEAR, 0xFFFFFFFFu);
    vic_wr(VIC_VECT_ADDR, 0);
    cpu_barrier();
    return 0;
}

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    (void)gicc_base;
    if (gicd_base) {
        g_base = gicd_base;
    }
    return intc_init();
}

int intc_cpu_init(void) {
    return 0;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}

int intc_enable(unsigned int irq) {
    if (irq >= 32U) {
        return -22;
    }
    vic_wr(VIC_INT_ENABLE, 1u << irq);
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq >= 32U) {
        return -22;
    }
    vic_wr(VIC_INT_EN_CLEAR, 1u << irq);
    return 0;
}

unsigned int intc_ack(void) {
    unsigned int status = vic_rd(VIC_IRQ_STATUS);
    if (!status) {
        return 1023U;
    }
    for (unsigned int irq = 0; irq < 32U; irq++) {
        if (status & (1u << irq)) {
            return irq;
        }
    }
    return 1023U;
}

void intc_eoi(unsigned int irq) {
    (void)irq;
    vic_wr(VIC_VECT_ADDR, 0);
    cpu_barrier();
}
