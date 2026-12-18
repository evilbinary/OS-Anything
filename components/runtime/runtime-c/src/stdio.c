/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Minimal freestanding vsnprintf/snprintf/sprintf implementation.
 * Supports flags '-'/'0'/'+'/' '/'#', decimal width (and '*'), precision
 * (and '.*'), length modifiers 'l'/'ll', and conversions
 * %c %s %d %i %u %o %x %X %p %%.
 */

#include "stdio.h"

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} oa_fmt_out_t;

static void fmt_putc(oa_fmt_out_t *out, char c) {
    if (out->buf && out->len < out->cap) {
        out->buf[out->len] = c;
    }
    out->len++;
}

static void fmt_pad(oa_fmt_out_t *out, char c, int count) {
    while (count-- > 0) {
        fmt_putc(out, c);
    }
}

static void fmt_text(oa_fmt_out_t *out, const char *text, int len,
                     int width, int left) {
    if (width > len && !left) {
        fmt_pad(out, ' ', width - len);
    }
    for (int i = 0; i < len; i++) {
        fmt_putc(out, text[i]);
    }
    if (width > len && left) {
        fmt_pad(out, ' ', width - len);
    }
}

static void fmt_number(oa_fmt_out_t *out, unsigned long long value,
                       unsigned int base, int upper, int negative,
                       const char *prefix, int width, int zero, int left,
                       int precision) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[32];
    int n = 0;
    if (value == 0 && precision != 0) {
        tmp[n++] = '0';
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = digits[value % base];
        value /= base;
    }
    int prefix_len = 0;
    while (prefix && prefix[prefix_len]) {
        prefix_len++;
    }
    int zeros = 0;
    if (precision > n) {
        zeros = precision - n;
    }
    int total = prefix_len + zeros + n;
    int padding = width > total ? width - total : 0;

    if (left) {
        for (int i = 0; i < prefix_len; i++) {
            fmt_putc(out, prefix[i]);
        }
        fmt_pad(out, '0', zeros);
        while (n > 0) {
            fmt_putc(out, tmp[--n]);
        }
        fmt_pad(out, ' ', padding);
        return;
    }

    if (zero && precision < 0) {
        zeros += padding;
        padding = 0;
    }
    fmt_pad(out, ' ', padding);
    for (int i = 0; i < prefix_len; i++) {
        fmt_putc(out, prefix[i]);
    }
    fmt_pad(out, '0', zeros);
    while (n > 0) {
        fmt_putc(out, tmp[--n]);
    }
    (void)negative;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args) {
    oa_fmt_out_t out;
    out.buf = buf;
    out.cap = size > 0 ? size - 1 : 0;
    out.len = 0;
    if (!fmt) {
        fmt = "";
    }
    while (*fmt) {
        if (*fmt != '%') {
            fmt_putc(&out, *fmt++);
            continue;
        }
        fmt++;
        int left = 0;
        int zero = 0;
        int plus = 0;
        int space = 0;
        int alt = 0;
        for (;;) {
            char c = *fmt;
            if (c == '-') {
                left = 1;
                fmt++;
            } else if (c == '0') {
                zero = 1;
                fmt++;
            } else if (c == '+') {
                plus = 1;
                fmt++;
            } else if (c == ' ') {
                space = 1;
                fmt++;
            } else if (c == '#') {
                alt = 1;
                fmt++;
            } else {
                break;
            }
        }
        if (left) {
            zero = 0;
        }
        int width = 0;
        if (*fmt == '*') {
            width = va_arg(args, int);
            if (width < 0) {
                left = 1;
                zero = 0;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
        }
        int precision = -1;
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            if (*fmt == '*') {
                precision = va_arg(args, int);
                if (precision < 0) {
                    precision = -1;
                }
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9') {
                    precision = precision * 10 + (*fmt - '0');
                    fmt++;
                }
            }
        }
        int long_count = 0;
        while (*fmt == 'l') {
            long_count++;
            fmt++;
        }
        if (*fmt == 'z') {
            long_count = 1;
            fmt++;
        }
        char spec = *fmt ? *fmt++ : 0;
        if (spec == '%') {
            fmt_putc(&out, '%');
        } else if (spec == 'c') {
            char c = (char)va_arg(args, int);
            int len = 1;
            if (width > len && !left) {
                fmt_pad(&out, ' ', width - len);
            }
            fmt_putc(&out, c);
            if (width > len && left) {
                fmt_pad(&out, ' ', width - len);
            }
        } else if (spec == 's') {
            const char *text = va_arg(args, const char *);
            if (!text) {
                text = "(null)";
            }
            int len = 0;
            while (text[len] && (precision < 0 || len < precision)) {
                len++;
            }
            fmt_text(&out, text, len, width, left);
        } else if (spec == 'd' || spec == 'i') {
            long long value;
            if (long_count >= 2) {
                value = va_arg(args, long long);
            } else if (long_count == 1) {
                value = va_arg(args, long);
            } else {
                value = va_arg(args, int);
            }
            int negative = value < 0;
            unsigned long long mag =
                negative ? (unsigned long long)(-(value + 1)) + 1ULL
                         : (unsigned long long)value;
            const char *prefix = "";
            if (negative) {
                prefix = "-";
            } else if (plus) {
                prefix = "+";
            } else if (space) {
                prefix = " ";
            }
            fmt_number(&out, mag, 10, 0, negative, prefix, width, zero,
                       left, precision);
        } else if (spec == 'u' || spec == 'o' || spec == 'x' || spec == 'X') {
            unsigned long long value;
            if (long_count >= 2) {
                value = va_arg(args, unsigned long long);
            } else if (long_count == 1) {
                value = va_arg(args, unsigned long);
            } else {
                value = va_arg(args, unsigned int);
            }
            unsigned int base = spec == 'u' ? 10U : (spec == 'o' ? 8U : 16U);
            const char *prefix = "";
            if (alt && value != 0) {
                if (spec == 'x') {
                    prefix = "0x";
                } else if (spec == 'X') {
                    prefix = "0X";
                } else if (spec == 'o') {
                    prefix = "0";
                }
            }
            fmt_number(&out, value, base, spec == 'X', 0, prefix, width,
                       zero, left, precision);
        } else if (spec == 'p') {
            unsigned long value = (unsigned long)va_arg(args, void *);
            fmt_number(&out, (unsigned long long)value, 16, 0, 0, "0x", 0,
                       0, 0, -1);
        } else if (spec) {
            fmt_putc(&out, '%');
            fmt_putc(&out, spec);
        } else {
            fmt_putc(&out, '%');
        }
    }
    if (size > 0) {
        size_t end = out.len < out.cap ? out.len : out.cap;
        if (buf) {
            buf[end] = 0;
        }
    }
    return (int)out.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, size, fmt, args);
    va_end(args);
    return n;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, (size_t)-1, fmt, args);
    va_end(args);
    return n;
}
