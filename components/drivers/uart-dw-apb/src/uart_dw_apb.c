/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * DesignWare APB 16550-compatible UART (RK3568 UART2 @ 0xfe660000,
 * RV1106/RV1103 UART2 @ 0xff4c0000).  Used both as the privileged kernel
 * console (physical base) and as the EL0 console driver (MMIO mapped at
 * 0x48600000).  When a non-zero clock is provided the baud divisor is
 * programmed for 115200 8N1; clock==0 keeps the firmware-programmed divisor.
 */

#include "serial.h"

#define UART_BASE_DEFAULT 0xFE660000UL

#define UART_RBR 0x00
#define UART_THR 0x00
#define UART_DLL 0x00
#define UART_IER 0x04
#define UART_DLH 0x04
#define UART_FCR 0x08
#define UART_IIR 0x08
#define UART_LCR 0x0C
#define UART_LSR 0x14
#define UART_USR 0x7C /* DesignWare UART Status Register (offset 0x1f << 2) */

#define UART_LSR_DR   0x01
#define UART_LSR_THRE 0x20
#define UART_LSR_TEMT 0x40
#define UART_IIR_BUSY 0x07

#define UART_LCR_8N1  0x03
#define UART_LCR_DLAB 0x83
#define UART_FCR_INIT 0x07

static unsigned long g_uart_base = UART_BASE_DEFAULT;
static volatile unsigned int *uart =
    (volatile unsigned int *)UART_BASE_DEFAULT;

static unsigned int rd(unsigned int off) {
    return uart[off / 4];
}

static void wr(unsigned int off, unsigned int value) {
    uart[off / 4] = value;
}

/* DesignWare APB UART raises a busy-detect interrupt if LCR is written while
 * the transmitter is busy; the LCR write may also be ignored.  Wait for the
 * transmitter to drain, rewrite on mismatch, and always read USR to clear a
 * latched busy-detect condition (otherwise IRQ stays asserted forever). */
static void wait_tx_empty(void) {
    for (int i = 0; i < 200000; i++) {
        if (rd(UART_LSR) & UART_LSR_TEMT) {
            return;
        }
    }
}

static void write_lcr(unsigned int value) {
    for (int attempt = 0; attempt < 4; attempt++) {
        wait_tx_empty();
        wr(UART_LCR, value);
        (void)rd(UART_USR);
        if ((rd(UART_LCR) & 0xFFu) == (value & 0xFFu)) {
            return;
        }
    }
    (void)rd(UART_USR);
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    if (base) {
        g_uart_base = base;
    }
    uart = (volatile unsigned int *)g_uart_base;
    wr(UART_IER, 0x00); /* polled console */
    if (clock) {
        /* 115200 8N1: divisor = uart_clk / (16 * baud). */
        unsigned long div = clock / (16UL * 115200UL);
        if (div == 0) {
            div = 1;
        }
        write_lcr(UART_LCR_DLAB);
        wr(UART_DLL, (unsigned int)(div & 0xFFUL));
        wr(UART_DLH, (unsigned int)((div >> 8) & 0xFFUL));
        write_lcr(UART_LCR_8N1);
    } else {
        /* clock == 0: keep the firmware-programmed divisor and baud rate. */
        write_lcr(UART_LCR_8N1);
    }
    wr(UART_FCR, UART_FCR_INIT);
    (void)rd(UART_USR);
    return 0;
}

int serial_init(void) {
    return serial_init_with_base(0, 0);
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

void serial_write(const char *s, unsigned long len) {
    if (!s) {
        return;
    }
    for (unsigned long i = 0; i < len; i++) {
        serial_putc(s[i]);
    }
}

void serial_puts(const char *s) {
    while (s && *s) {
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
    (void)rd(UART_USR);
    wr(UART_IER, 0x01); /* received-data-available interrupt */
    (void)rd(UART_USR);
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
    if ((rd(UART_IIR) & 0x0Fu) == UART_IIR_BUSY) {
        (void)rd(UART_USR);
    }
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(rd(UART_RBR) & 0xFFu);
}
