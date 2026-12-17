/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU riscv virt NS16550A UART0 at 0x10000000.
 */

#include "serial.h"

#define UART_BASE_DEFAULT 0x10000000UL

#define UART_RBR 0
#define UART_THR 0
#define UART_IER 1
#define UART_FCR 2
#define UART_LCR 3
#define UART_LSR 5
#define UART_IIR 2
#define UART_MCR 4

#define UART_LSR_DR (1U << 0)
#define UART_LSR_THRE (1U << 5)
#define UART_LCR_8N1 0x03
#define UART_FCR_ENABLE 0x07
#define UART_IER_RX 0x01

static unsigned long g_uart_base = UART_BASE_DEFAULT;
static unsigned long g_uart_clock;
static volatile unsigned char *uart =
    (volatile unsigned char *)UART_BASE_DEFAULT;

int serial_init_with_base(unsigned long base, unsigned long clock) {
    if (base) {
        g_uart_base = base;
    }
    g_uart_clock = clock;
    return serial_init();
}

int serial_init(void) {
    uart = (volatile unsigned char *)g_uart_base;
    /* OpenSBI already configured baud; keep 8N1 and enable/clear FIFOs. */
    (void)g_uart_clock;
    uart[UART_IER] = 0;
    uart[UART_LCR] = UART_LCR_8N1;
    uart[UART_FCR] = UART_FCR_ENABLE;
    (void)uart[UART_RBR];
    (void)uart[UART_IIR];
    (void)uart[UART_MCR];
    return 0;
}

static void uart_putc_raw(char c) {
    if (c == '\n') {
        while ((uart[UART_LSR] & UART_LSR_THRE) == 0) {
        }
        uart[UART_THR] = '\r';
    }
    while ((uart[UART_LSR] & UART_LSR_THRE) == 0) {
    }
    uart[UART_THR] = (unsigned char)c;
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
    char out[16];
    int i = 0;
    while (n > 0) {
        out[i++] = buf[--n];
    }
    serial_write(out, (unsigned long)i);
}

void serial_putu(unsigned long long v) {
    static const unsigned long long pow10[20] = {
        10000000000000000000ULL, 1000000000000000000ULL,
        100000000000000000ULL, 10000000000000000ULL,
        1000000000000000ULL, 100000000000000ULL,
        10000000000000ULL, 1000000000000ULL,
        100000000000ULL, 10000000000ULL,
        1000000000ULL, 100000000ULL,
        10000000ULL, 1000000ULL,
        100000ULL, 10000ULL,
        1000ULL, 100ULL, 10ULL, 1ULL,
    };
    char out[20];
    int n = 0;
    int started = 0;
    for (int i = 0; i < 20; i++) {
        unsigned int digit = 0;
        unsigned long long base = pow10[i];
        while (v >= base) {
            v -= base;
            digit++;
        }
        if (digit || started || i == 19) {
            out[n++] = (char)('0' + digit);
            started = 1;
        }
    }
    if (n == 0) {
        out[n++] = '0';
    }
    serial_write(out, (unsigned long)n);
}

int serial_rx_irq_enable(void) {
    if (!uart) {
        return -1;
    }
    uart[UART_IER] |= UART_IER_RX;
    return 0;
}

int serial_rx_irq_disable(void) {
    if (!uart) {
        return -1;
    }
    uart[UART_IER] &= (unsigned char)~UART_IER_RX;
    return 0;
}

int serial_has_input(void) {
    return (uart[UART_LSR] & UART_LSR_DR) != 0;
}

int serial_getc(void) {
    if (!serial_has_input()) {
        return -1;
    }
    return (int)(uart[UART_RBR] & 0xFFU);
}
