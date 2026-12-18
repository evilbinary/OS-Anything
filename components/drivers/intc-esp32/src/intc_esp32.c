/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Minimal ESP32 / ESP32-C3 interrupt-controller backend.
 * Routes TIMG0 T0 to a CPU interrupt line through the ESP32 interrupt matrix.
 */

#include "intc.h"
#include "cpu.h"

#if defined(__XTENSA__)
#define OA_INTC_MATRIX_BASE 0x3ff00000UL
#define OA_INTC_MATRIX_MAP_OFF 0x104UL
#define OA_INTC_TIMG_SOURCE 14U
#define OA_INTC_TIMG_LINE 0U
#elif defined(__riscv) && __riscv_xlen == 32
#define OA_INTC_MATRIX_BASE 0x600c2000UL
#define OA_INTC_MATRIX_MAP_OFF 0x0UL
#define OA_INTC_TIMG_SOURCE 32U
#define OA_INTC_TIMG_LINE 1U
#else
#error "intc-esp32 requires Xtensa ESP32 or RISC-V 32 ESP32-C3"
#endif

#define OA_TIMER_IRQ 1U

static unsigned long g_gicd = OA_INTC_MATRIX_BASE;
static unsigned long g_gicc;
static int g_ready;

static inline void intc_wr(unsigned long off, unsigned int value) {
    *(volatile unsigned int *)(g_gicd + off) = value;
}

static inline unsigned int intc_rd(unsigned long off) {
    return *(volatile unsigned int *)(g_gicd + off);
}

int intc_init_with_base(unsigned long gicd_base, unsigned long gicc_base) {
    if (gicd_base) {
        g_gicd = gicd_base;
    }
    g_gicc = gicc_base;
    g_ready = 0;
    return intc_init();
}

int intc_init(void) {
    if (g_ready) {
        return 0;
    }
    intc_wr(OA_INTC_MATRIX_MAP_OFF + OA_INTC_TIMG_SOURCE * 4U,
            OA_INTC_TIMG_LINE);
#if defined(__riscv) && __riscv_xlen == 32
    /* Line priorities start at 0x118; threshold is 0x194; enable is 0x104. */
    intc_wr(0x118U + (OA_INTC_TIMG_LINE - 1U) * 4U, 1U);
    intc_wr(0x194U, 0U);
    intc_wr(0x104U, 0U);
#else
    (void)g_gicc;
#endif
    cpu_barrier();
    g_ready = 1;
    return 0;
}

int intc_cpu_init(void) {
    return 0;
}

int intc_enable(unsigned int irq) {
    if (irq != OA_TIMER_IRQ) {
        return -22;
    }
#if defined(__riscv) && __riscv_xlen == 32
    intc_wr(0x104U, intc_rd(0x104U) | (1U << OA_INTC_TIMG_LINE));
    cpu_barrier();
#endif
    return 0;
}

int intc_disable(unsigned int irq) {
    if (irq != OA_TIMER_IRQ) {
        return -22;
    }
#if defined(__riscv) && __riscv_xlen == 32
    intc_wr(0x104U, intc_rd(0x104U) & ~(1U << OA_INTC_TIMG_LINE));
    cpu_barrier();
#endif
    return 0;
}

unsigned int intc_ack(void) {
#if defined(__XTENSA__)
    unsigned int cause;
    __asm__ volatile("rsr %0, exccause" : "=r"(cause));
    return cause == 4U ? OA_TIMER_IRQ : 1020U;
#else
    unsigned long mcause;
    __asm__ volatile("csrr %0, mcause" : "=r"(mcause));
    if ((mcause & (1UL << 31)) &&
        (mcause & 0x1fUL) == OA_INTC_TIMG_LINE) {
        return OA_TIMER_IRQ;
    }
    return 1020U;
#endif
}

void intc_eoi(unsigned int irq) {
    (void)irq;
}

int intc_send_ipi(unsigned int cpu, unsigned int irq) {
    (void)cpu;
    (void)irq;
    return -22;
}
