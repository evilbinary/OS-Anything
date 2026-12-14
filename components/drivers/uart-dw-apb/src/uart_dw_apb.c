/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 UART2, DesignWare APB 16550-compatible.
 * U-Boot already configures the pinmux and 1500000 8N1 divisor, so do not
 * touch DLL/DLH here.
 */

#include "serial.h"

#define UART_BASE 0xFE660000UL

#define UART_RBR 0x00
#define UART_THR 0x00
#define UART_IER 0x04
#define UART_FCR 0x08
#define UART_LCR 0x0C
#define UART_LSR 0x14

#define UART_LSR_DR   0x01
#define UART_LSR_THRE 0x20

#define UART_LCR_8N1  0x03
#define UART_FCR_INIT 0x07

static volatile unsigned int *const uart =
    (volatile unsigned int *)UART_BASE;

static unsigned int rd(unsigned int off) {
    return uart[off / 4];
}

static void wr(unsigned int off, unsigned int value) {
    uart[off / 4] = value;
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    (void)base;
    (void)clock;
    return serial_init();
}

int serial_init(void) {
    wr(UART_IER, 0x00);       /* polled console */
    wr(UART_LCR, UART_LCR_8N1); /* DLAB=0; keep U-Boot divisor */
    wr(UART_FCR, UART_FCR_INIT);
    return 0;
}

void serial_putc(char c) {
    if (c == '\n') {
        serial_putc('\r');
    }
    for (int i = 0; i < 2000; i++) {
        if (rd(UART_LSR) & UART_LSR_THRE) {
            break;
        }
    }
    wr(UART_THR, (unsigned int)(unsigned char)c);
}

void serial_puts(const char *s) {
    while (*s) {
        serial_putc(*s++);
    }
}

void serial_puthex(unsigned long long value) {
    char buf[16];
    int i = 0;
    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value > 0 && i < (int)sizeof(buf)) {
        unsigned int d = (unsigned int)(value & 0xFU);
        buf[i++] = (char)(d < 10U ? ('0' + d) : ('a' + d - 10U));
        value >>= 4;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

void serial_putu(unsigned long long value) {
    char buf[32];
    int i = 0;
    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value > 0 && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (int)(value % 10));
        value /= 10;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

int serial_rx_irq_enable(void) {
    wr(UART_IER, 0x01); /* received-data-available interrupt */
    return 0;
}

int serial_rx_irq_disable(void) {
    wr(UART_IER, 0x00);
    return 0;
}

int serial_has_input(void) {
    return (rd(UART_LSR) & UART_LSR_DR) != 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(rd(UART_RBR) & 0xFFu);
}
