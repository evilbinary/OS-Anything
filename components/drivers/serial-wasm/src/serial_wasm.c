/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly serial driver backed by the wasm host console imports.
 * Host imports are confined to this low-level driver; libuser/backend/wasm
 * never imports them.
 */

#include "serial.h"

extern long oa_host_console_write(int fd, const char *buf, unsigned long len)
    __attribute__((import_module("oa"), import_name("console_write")));
extern long oa_host_console_read(char *buf, unsigned long len)
    __attribute__((import_module("oa"), import_name("console_read")));
extern long oa_host_console_has_input(void)
    __attribute__((import_module("oa"), import_name("console_has_input")));

int serial_init_with_base(unsigned long base, unsigned long clock) {
    (void)base;
    (void)clock;
    return 0;
}

int serial_init(void) {
    return 0;
}

void serial_putc(char c) {
    oa_host_console_write(1, &c, 1);
}

void serial_write(const char *s, unsigned long len) {
    if (!s || len == 0) {
        return;
    }
    oa_host_console_write(1, s, len);
}

void serial_puts(const char *s) {
    if (!s) {
        return;
    }
    unsigned long len = 0;
    while (s[len]) {
        len++;
    }
    if (len) {
        oa_host_console_write(1, s, len);
    }
}

void serial_putu(unsigned long long v) {
    char buf[24];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    }
    while (v > 0 && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

void serial_puthex(unsigned long long v) {
    static const char digits[] = "0123456789abcdef";
    serial_puts("0x");
    char buf[16];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    }
    while (v > 0 && n < (int)sizeof(buf)) {
        buf[n++] = digits[v & 0xfULL];
        v >>= 4;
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
    return oa_host_console_has_input() > 0 ? 1 : 0;
}

int serial_getc(void) {
    char c = 0;
    long n = oa_host_console_read(&c, 1);
    if (n <= 0) {
        return -1;
    }
    return (int)(unsigned char)c;
}
