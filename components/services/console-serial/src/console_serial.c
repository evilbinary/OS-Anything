/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * console.v1 provider over the serial.v1 driver interface.
 */

#include "console.h"
#include "serial.h"

int console_init(void) {
    return serial_init();
}

int console_init_with_base(unsigned long base, unsigned int clock) {
    return serial_init_with_base(base, (unsigned long)clock);
}

void console_putc(char c) {
    serial_putc(c);
}

void console_puts(const char *s) {
    serial_puts(s);
}

void console_putdec(unsigned long value) {
    serial_putu((unsigned long long)value);
}

void console_puthex(unsigned long value) {
    serial_puts("0x");
    serial_puthex((unsigned long long)value);
}
