/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Intel 8259A dual PIC (x86-64 QEMU q35).
 * Master PIC vectors 32..39, slave PIC vectors 40..47 (cascade on IRQ2).
 */

#include "intc.h"
#include "cpu.h"

#define PIC1_CMD 0x20
#define PIC1_DATA 0x21
#define PIC2_CMD 0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI 0x20
#define PIC_READ_ISR 0x0B
#define PIC_VECTOR_BASE 0x20
#define PIC_IRQ_COUNT 16U
#define IRQ_SPURIOUS 1023U

static unsigned short g_mask = 0xFFFFU;
static int g_ready;

static inline void outb(unsigned short port, unsigned char value) {
    __asm__ volatile("outb %0, %1" :: "a"(value), "Nd"(port));
}

static inline unsigned char inb(unsigned short port) {
    unsigned char value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void io_wait(void) {
    outb(0x80, 0);
}

static unsigned char pic_read_isr(unsigned short cmd_port) {
    outb(cmd_port, PIC_READ_ISR);
    return inb(cmd_port);
}

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    (void)gicd_base;
    (void)gicc_base;
    g_ready = 0;
    return intc_init();
}

int intc_init(void) {
    if (g_ready) {
        return 0;
    }
    outb(PIC1_CMD, 0x11);
    io_wait();
    outb(PIC2_CMD, 0x11);
    io_wait();
    outb(PIC1_DATA, (unsigned char)PIC_VECTOR_BASE);
    io_wait();
    outb(PIC2_DATA, (unsigned char)(PIC_VECTOR_BASE + 8));
    io_wait();
    outb(PIC1_DATA, 0x04); /* slave on IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02);
    io_wait();
    outb(PIC1_DATA, 0x01); /* 8086 mode */
    io_wait();
    outb(PIC2_DATA, 0x01);
    io_wait();
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
    g_mask = 0xFFFFU;
    cpu_barrier();
    g_ready = 1;
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq >= PIC_IRQ_COUNT) {
        return -22;
    }
    g_mask &= (unsigned short)~(1U << irq);
    if (irq >= 8U) {
        g_mask &= (unsigned short)~(1U << 2);
    }
    outb(PIC1_DATA, (unsigned char)(g_mask & 0xFFU));
    outb(PIC2_DATA, (unsigned char)((g_mask >> 8) & 0xFFU));
    cpu_barrier();
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq >= PIC_IRQ_COUNT) {
        return -22;
    }
    g_mask |= (unsigned short)(1U << irq);
    outb(PIC1_DATA, (unsigned char)(g_mask & 0xFFU));
    outb(PIC2_DATA, (unsigned char)((g_mask >> 8) & 0xFFU));
    cpu_barrier();
    return 0;
}

unsigned int intc_ack(void) {
    unsigned char master = pic_read_isr(PIC1_CMD);
    if (master == 0) {
        return IRQ_SPURIOUS;
    }
    for (unsigned int i = 0; i < 8U; i++) {
        if ((master & (1U << i)) == 0) {
            continue;
        }
        if (i == 2U) {
            unsigned char slave = pic_read_isr(PIC2_CMD);
            if (slave == 0) {
                return IRQ_SPURIOUS;
            }
            for (unsigned int j = 0; j < 8U; j++) {
                if (slave & (1U << j)) {
                    return 8U + j;
                }
            }
            return IRQ_SPURIOUS;
        }
        return i;
    }
    return IRQ_SPURIOUS;
}

void intc_eoi(unsigned int irq) {
    if (irq >= PIC_IRQ_COUNT) {
        return;
    }
    if (irq >= 8U) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
    cpu_barrier();
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}
