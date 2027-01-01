/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 *
 * Minimal polled PL011 console for the EL2 monitor.
 */

#include "hyp.h"

#define UART_DR (*(volatile u32 *)(HYP_UART_BASE + 0x00UL))
#define UART_FR (*(volatile u32 *)(HYP_UART_BASE + 0x18UL))
#define UART_IBRD (*(volatile u32 *)(HYP_UART_BASE + 0x24UL))
#define UART_FBRD (*(volatile u32 *)(HYP_UART_BASE + 0x28UL))
#define UART_LCR_H (*(volatile u32 *)(HYP_UART_BASE + 0x2CUL))
#define UART_CR (*(volatile u32 *)(HYP_UART_BASE + 0x30UL))

#define UART_FR_TXFF (1U << 5)

void hyp_uart_init(void) {
    UART_CR = 0;
    UART_IBRD = 13;
    UART_FBRD = 1;
    UART_LCR_H = 0x70; /* 8N1, FIFO enabled */
    UART_CR = 0x301;   /* UARTEN | TXE | RXE */
}

void hyp_putc(char c) {
    while (UART_FR & UART_FR_TXFF) {
    }
    UART_DR = (u32)(u8)c;
}

void hyp_puts(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        hyp_putc(*s++);
    }
}

void hyp_puthex(u64 value) {
    static const char digits[] = "0123456789abcdef";
    char buf[18];
    int i = 0;
    hyp_puts("0x");
    if (value == 0) {
        hyp_putc('0');
        return;
    }
    while (value && i < 16) {
        buf[i++] = digits[value & 0xFUL];
        value >>= 4;
    }
    while (i > 0) {
        hyp_putc(buf[--i]);
    }
}

void hyp_putdec(u64 value) {
    char buf[24];
    int i = 0;
    if (value == 0) {
        hyp_putc('0');
        return;
    }
    while (value && i < 23) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (i > 0) {
        hyp_putc(buf[--i]);
    }
}

void hyp_halt(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

void hyp_qemu_exit(void) {
    register u64 x0 __asm__("x0") = 0x18;    /* SYS_EXIT */
    register u64 x1 __asm__("x1") = 0x20026; /* ADP_Stopped_ApplicationExit */
    __asm__ volatile("hlt #0xf000" : "+r"(x0) : "r"(x1) : "memory");
    hyp_halt();
}
