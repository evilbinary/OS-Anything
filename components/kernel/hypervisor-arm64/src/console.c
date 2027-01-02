/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Thin log formatting helpers over the serial.v1 driver component.
 */

#include "serial.h"
#include "hyp.h"

void hyp_console_init(unsigned long base, unsigned long clock) {
    serial_init_with_base(base, clock);
}

void hyp_putc(char c) {
    serial_putc(c);
}

void hyp_puts(const char *s) {
    serial_puts(s);
}

void hyp_puthex(u64 value) {
    hyp_puts("0x");
    serial_puthex((unsigned long long)value);
}

void hyp_putdec(u64 value) {
    serial_putu((unsigned long long)value);
}
