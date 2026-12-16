/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#include "klog.h"
#include "cpu.h"
#include "serial.h"

#define KLOG_LINE_MAX 256

typedef __builtin_va_list klog_va_list;

static const char *klog_level_name(int level) {
    switch (level) {
    case KLOG_LEVEL_DEBUG:
        return "DEBUG";
    case KLOG_LEVEL_INFO:
        return "INFO";
    case KLOG_LEVEL_WARN:
        return "WARN";
    case KLOG_LEVEL_ERROR:
        return "ERROR";
    default:
        return "LOG";
    }
}

/* Byte store through volatile: klog runs before mmu_enable() on Pi5, where
 * stack writes are Device memory.  The compiler otherwise merges the space
 * padding loop into an unaligned strh at line[1], which faults on real
 * hardware (QEMU tolerates it). */
static char *klog_putc(char *p, char *end, char c) {
    if (p < end) {
        *(volatile char *)p = c;
        p++;
    }
    return p;
}

static char *klog_put(char *p, char *end, const char *text) {
    if (!text) {
        text = "(null)";
    }
    while (*text && p < end) {
        p = klog_putc(p, end, *text++);
    }
    return p;
}

static char *klog_uint(char *p, char *end, unsigned long long value,
                       unsigned int base, int upper) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[24];
    unsigned int n = 0;
    do {
        tmp[n++] = digits[value % base];
        value /= base;
    } while (value > 0);
    while (n > 0) {
        p = klog_putc(p, end, tmp[--n]);
    }
    return p;
}

static char *klog_timestamp(char *p, char *end) {
    unsigned long long freq = cpu_counter_freq();
    unsigned long long now = cpu_counter_read();
    unsigned long long sec = freq ? now / freq : 0;
    unsigned long long us = freq ? (now % freq) * 1000000ULL / freq : 0;

    char tmp[24];
    unsigned int n = 0;
    do {
        tmp[n++] = (char)('0' + sec % 10);
        sec /= 10;
    } while (sec > 0);
    p = klog_putc(p, end, '[');
    for (unsigned int pad = n < 5 ? 5 - n : 0; pad > 0; pad--) {
        p = klog_putc(p, end, ' ');
    }
    while (n > 0) {
        p = klog_putc(p, end, tmp[--n]);
    }
    p = klog_putc(p, end, '.');
    char frac[6];
    for (int i = 5; i >= 0; i--) {
        frac[i] = (char)('0' + us % 10);
        us /= 10;
    }
    for (int i = 0; i < 6; i++) {
        p = klog_putc(p, end, frac[i]);
    }
    return klog_put(p, end, "] ");
}

void klog_log(int level, const char *fmt, ...) {
    char line[KLOG_LINE_MAX];
    char *end = line + sizeof(line) - 2;
    char *p = klog_timestamp(line, end);
    p = klog_putc(p, end, '[');
    p = klog_put(p, end, klog_level_name(level));
    p = klog_put(p, end, "] ");

    klog_va_list ap;
    __builtin_va_start(ap, fmt);
    if (fmt) {
        while (*fmt && p < end) {
            if (*fmt != '%') {
                p = klog_putc(p, end, *fmt++);
                continue;
            }
            fmt++;
            int lng = 0;
            while (*fmt == 'l') {
                lng++;
                fmt++;
            }
            char spec = *fmt ? *fmt++ : '%';
            if (spec == '%') {
                p = klog_putc(p, end, '%');
            } else if (spec == 'c') {
                p = klog_putc(p, end, (char)__builtin_va_arg(ap, int));
            } else if (spec == 's') {
                p = klog_put(p, end, __builtin_va_arg(ap, const char *));
            } else if (spec == 'd' || spec == 'i') {
                long long value;
                if (lng == 0) {
                    value = __builtin_va_arg(ap, int);
                } else if (lng == 1) {
                    value = __builtin_va_arg(ap, long);
                } else {
                    value = __builtin_va_arg(ap, long long);
                }
                if (value < 0) {
                    p = klog_putc(p, end, '-');
                    value = -value;
                }
                p = klog_uint(p, end, (unsigned long long)value, 10, 0);
            } else if (spec == 'u' || spec == 'x' || spec == 'X') {
                unsigned long long value;
                if (lng == 0) {
                    value = __builtin_va_arg(ap, unsigned int);
                } else if (lng == 1) {
                    value = __builtin_va_arg(ap, unsigned long);
                } else {
                    value = __builtin_va_arg(ap, unsigned long long);
                }
                p = klog_uint(p, end, value,
                              spec == 'u' ? 10 : 16, spec == 'X');
            } else {
                p = klog_put(p, end, "%");
                p = klog_putc(p, end, spec);
            }
        }
    }
    __builtin_va_end(ap);
    if (p > line && *(volatile char *)(p - 1) != '\n' &&
        p < line + sizeof(line) - 1) {
        p = klog_putc(p, end, '\n');
    }
    *(volatile char *)p = 0;
    serial_puts(line);
}
