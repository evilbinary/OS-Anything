/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Espressif UART0 polled driver shared by ESP32 (Xtensa) and ESP32-C3.
 * Register map (32-bit MMIO):
 *   0x00 FIFO, 0x14 CLKDIV, 0x1c STATUS (TXFIFO_CNT bits 23:16,
 *   RXFIFO_CNT bits 7:0), 0x20 CONF0.
 * QEMU's ESP32/ESP32-C3 UART model accepts FIFO writes directly after reset.
 */

#include "serial.h"

#define UART_BASE_DEFAULT 0x3ff40000UL
#define UART_FIFO 0x00
#define UART_CLKDIV 0x14
#define UART_STATUS 0x1c
#define UART_CONF0 0x20
#define UART_CONF0_RST_FIFO ((1u << 17) | (1u << 18))

static volatile unsigned int *g_uart;
static unsigned long g_uart_clock;

static unsigned int uart_rd(unsigned int off) {
    return g_uart[off / 4];
}

static void uart_wr(unsigned int off, unsigned int value) {
    g_uart[off / 4] = value;
}

int serial_init_with_base(unsigned long base, unsigned long clock) {
    g_uart = (volatile unsigned int *)(base ? base : UART_BASE_DEFAULT);
    g_uart_clock = clock;
    return serial_init();
}

int serial_init(void) {
    if (!g_uart) {
        g_uart = (volatile unsigned int *)UART_BASE_DEFAULT;
    }
    if (g_uart_clock) {
        /* 115200 8N1, APB clock div approximation used by the QEMU model. */
        unsigned long div = (g_uart_clock << 4) / 115200UL;
        uart_wr(UART_CLKDIV,
                (unsigned int)((div & 0xFFFFFUL) |
                               ((div & 0xFUL) << 16)));
        (void)uart_rd(UART_STATUS);
    }
    unsigned int conf = uart_rd(UART_CONF0);
    uart_wr(UART_CONF0, conf | UART_CONF0_RST_FIFO);
    uart_wr(UART_CONF0, conf & ~UART_CONF0_RST_FIFO);
    return 0;
}

static void uart_putc_raw(char c) {
    if (!g_uart) {
        g_uart = (volatile unsigned int *)UART_BASE_DEFAULT;
    }
    if (c == '\n') {
        uart_putc_raw('\r');
    }
    for (unsigned int i = 0; i < 100000; i++) {
        unsigned int count = (uart_rd(UART_STATUS) >> 16) & 0xffu;
        if (count < 120u) {
            break;
        }
    }
    uart_wr(UART_FIFO, (unsigned int)(unsigned char)c);
}

void serial_putc(char c) {
    uart_putc_raw(c);
}

void serial_write(const char *s, unsigned long len) {
    if (!s) {
        return;
    }
    for (unsigned long i = 0; i < len; i++) {
        uart_putc_raw(s[i]);
    }
}

void serial_puts(const char *s) {
    if (!s) {
        return;
    }
    unsigned long len = 0;
    while (s[len]) {
        len++;
    }
    serial_write(s, len);
}

void serial_puthex(unsigned long long v) {
    char buf[16];
    int n = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v && n < (int)sizeof(buf)) {
        unsigned int d = (unsigned int)(v & 0xFU);
        buf[n++] = (char)(d < 10U ? ('0' + d) : ('a' + d - 10U));
        v >>= 4;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

void serial_putu(unsigned long long v) {
    char buf[32];
    int n = 0;
    if (v == 0) {
        serial_putc('0');
        return;
    }
    while (v > 0 && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (int)(v % 10ULL));
        v /= 10ULL;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

int serial_rx_irq_enable(void) {
    return 0;
}

int serial_rx_irq_disable(void) {
    return 0;
}

int serial_has_input(void) {
    if (!g_uart) {
        return 0;
    }
    return (uart_rd(UART_STATUS) & 0xffu) != 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(uart_rd(UART_FIFO) & 0xffu);
}
