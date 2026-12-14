/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "serial.h"

#define UART0_BASE_DEFAULT 0x09000000UL
#define UART_DR    0x00
#define UART_FR    0x18
#define UART_IBRD  0x24
#define UART_FBRD  0x28
#define UART_LCR_H 0x2C
#define UART_CR    0x30
#define UART_IFLS  0x34
#define UART_IMSC  0x38
#define UART_ICR   0x44

#define UART_FR_TXFF (1u << 5)
#define UART_FR_RXFE (1u << 4)
#define UART_RXIM (1u << 4)
#define UART_RTIM (1u << 6)
#define UART_ICR_ALL 0x7FFu

static volatile unsigned int *uart =
    (volatile unsigned int *)UART0_BASE_DEFAULT;
static unsigned long g_uart_base = UART0_BASE_DEFAULT;
static unsigned long g_uart_clock;

int serial_init_with_base(unsigned long base, unsigned long clock) {
    if (base) {
        g_uart_base = base;
    }
    g_uart_clock = clock;
    return serial_init();
}

int serial_init(void) {
    uart = (volatile unsigned int *)g_uart_base;
    unsigned long clock = g_uart_clock;

    if (clock) {
        /* Reconfigure only when the caller knows the real UART clock. */
        uart[UART_CR / 4] = 0;
        unsigned long div = 16UL * 115200UL;
        unsigned int ibrd = (unsigned int)(clock / div);
        unsigned long rem = clock % div;
        unsigned int fbrd =
            (unsigned int)((rem * 64UL + div / 2UL) / div);
        if (fbrd > 63U) {
            fbrd = 63U;
        }
        uart[UART_IBRD / 4] = ibrd;
        uart[UART_FBRD / 4] = fbrd;
    }
    /* clock == 0: keep the firmware-programmed divisors and baud rate. */
    uart[UART_LCR_H / 4] = 0x70;
    uart[UART_CR / 4] = 0x301;
    return 0;
}

void serial_putc(char c) {
    if (c == '\n') {
        while (uart[UART_FR / 4] & UART_FR_TXFF) {
        }
        uart[UART_DR / 4] = '\r';
    }
    while (uart[UART_FR / 4] & UART_FR_TXFF) {
    }
    uart[UART_DR / 4] = (unsigned int)(unsigned char)c;
}

void serial_puts(const char *s) {
    while (*s) {
        serial_putc(*s++);
    }
}

void serial_puthex(unsigned long long v) {
    char buf[16];
    int i = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v && i < (int)sizeof(buf)) {
        unsigned int d = (unsigned int)(v & 0xFU);
        buf[i++] = (char)(d < 10U ? ('0' + d) : ('a' + d - 10U));
        v >>= 4;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

void serial_putu(unsigned long long v) {
    char buf[32];
    int i = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v > 0 && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

int serial_rx_irq_enable(void) {
    if (!uart) {
        return -1;
    }
    /* RX/TX FIFO trigger at 1/8; RXIM handles the threshold and RTIM handles
     * the receive-timeout case so a single byte still raises an interrupt. */
    uart[UART_IFLS / 4] = 0;
    uart[UART_ICR / 4] = UART_ICR_ALL;
    uart[UART_IMSC / 4] = UART_RXIM | UART_RTIM;
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

int serial_rx_irq_disable(void) {
    if (!uart) {
        return -1;
    }
    uart[UART_IMSC / 4] = 0;
    uart[UART_ICR / 4] = UART_ICR_ALL;
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

int serial_has_input(void) {
    return (uart[UART_FR / 4] & UART_FR_RXFE) == 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(uart[UART_DR / 4] & 0xFFu);
}
