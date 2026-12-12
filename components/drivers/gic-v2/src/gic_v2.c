/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "intc.h"
#include "cpu.h"

#define GICD_BASE 0x08000000UL
#define GICC_BASE 0x08010000UL

#define GICD_CTLR       0x000
#define GICD_ISENABLER0 0x100
#define GICD_ICENABLER0 0x180
#define GICD_IPRIORITYR 0x400
#define GICD_ITARGETSR  0x800
#define GICD_SGIR       0xF00

#define GICC_CTLR 0x000
#define GICC_PMR  0x004
#define GICC_IAR  0x00C
#define GICC_EOIR 0x010

static volatile unsigned int *const gicd = (volatile unsigned int *)GICD_BASE;
static volatile unsigned int *const gicc = (volatile unsigned int *)GICC_BASE;

int intc_init(void) {
    gicd[GICD_CTLR / 4] = 0;
    gicc[GICC_CTLR / 4] = 0;
    gicd[GICD_CTLR / 4] = 1;
    gicc[GICC_PMR / 4] = 0xFF;
    gicc[GICC_CTLR / 4] = 1;
    cpu_barrier();
    return 0;
}

int intc_cpu_init(void) {
    gicc[GICC_PMR / 4] = 0xFF;
    gicc[GICC_CTLR / 4] = 1;
    cpu_barrier();
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq >= 1020) {
        return -22;
    }
    if (irq < 32) {
        volatile unsigned char *prio = (volatile unsigned char *)gicd;
        volatile unsigned char *target = (volatile unsigned char *)gicd;
        prio[GICD_IPRIORITYR + irq] = 0xA0;
        target[GICD_ITARGETSR + irq] = 0x01;
        gicd[GICD_ISENABLER0 / 4] = 1u << irq;
        cpu_barrier();
    }
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq >= 1020) {
        return -22;
    }
    if (irq < 32) {
        gicd[GICD_ICENABLER0 / 4] = 1u << irq;
        cpu_barrier();
    }
    return 0;
}

unsigned int intc_ack(void) {
    return gicc[GICC_IAR / 4] & 0x3FFu;
}

void intc_eoi(unsigned int irq) {
    gicc[GICC_EOIR / 4] = irq;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    if (cpu > 7 || irq > 15) {
        return -22;
    }
    gicd[GICD_SGIR / 4] = (1u << (16 + cpu)) | irq;
    cpu_barrier();
    return 0;
}
