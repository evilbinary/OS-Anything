/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Lightweight scanf family for the musl port.  Supports the common integer
 * (%d/%i/%u/%o/%x/%p with size modifiers), string (%s), character (%c),
 * whitespace and literal conversions without pulling in floating point or
 * locale multiplication code.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int (*get)(void *ctx);
    void *ctx;
    int has_pushback;
    int pushback;
} scan_src_t;

typedef struct {
    const char *text;
    unsigned long pos;
} scan_str_t;

static int scan_get(scan_src_t *src) {
    if (src->has_pushback) {
        src->has_pushback = 0;
        return src->pushback;
    }
    return src->get(src->ctx);
}

static void scan_unget(scan_src_t *src, int c) {
    if (c != EOF && !src->has_pushback) {
        src->has_pushback = 1;
        src->pushback = c;
    }
}

static int scan_str_get(void *ctx) {
    scan_str_t *s = (scan_str_t *)ctx;
    unsigned char c = (unsigned char)s->text[s->pos];
    if (c == 0) {
        return EOF;
    }
    s->pos++;
    return c;
}

static int scan_file_get(void *ctx) {
    return fgetc((FILE *)ctx);
}

static int is_space_char(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\f' || c == '\v';
}

static int is_digit_char(int c) {
    return c >= '0' && c <= '9';
}

static int digit_value(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void skip_space(scan_src_t *src) {
    int c;
    do {
        c = scan_get(src);
    } while (c != EOF && is_space_char(c));
    scan_unget(src, c);
}

typedef struct {
    int sign;
    int base;
    int width;
    int suppress;
    int size; /* -2 hh, -1 h, 0 int, 1 long, 2 long long */
} scan_int_spec_t;

static int scan_integer(scan_src_t *src, scan_int_spec_t *spec,
                        unsigned long long *out, int *neg_out) {
    skip_space(src);
    int count = 0;
    int c = scan_get(src);
    if (c == EOF) {
        return 0;
    }
    int neg = 0;
    if (c == '+' || c == '-') {
        neg = c == '-';
        count++;
        c = scan_get(src);
    }
    int base = spec->base;
    int width = spec->width;
    unsigned long long value = 0;
    int digits = 0;

    if (base == 0) {
        base = 10;
        if (c == '0') {
            if (width == 0 || count < width) {
                int c2 = scan_get(src);
                if (c2 == 'x' || c2 == 'X') {
                    base = 16;
                    count += 2;
                    c = scan_get(src);
                } else {
                    base = 8;
                    value = 0;
                    digits = 1;
                    count++;
                    c = c2;
                }
            }
        }
    } else if (base == 16 && c == '0') {
        int c2 = scan_get(src);
        if (c2 == 'x' || c2 == 'X') {
            count += 2;
            c = scan_get(src);
        } else {
            digits = 1;
            value = 0;
            count++;
            c = c2;
        }
    }

    while (c != EOF && (width == 0 || count < width)) {
        int d = digit_value(c);
        if (d < 0 || d >= base) {
            break;
        }
        digits++;
        if (value > (~0ULL - (unsigned long long)d) /
                        (unsigned long long)base) {
            value = ~0ULL;
        } else {
            value = value * (unsigned long long)base +
                    (unsigned long long)d;
        }
        count++;
        c = scan_get(src);
    }
    scan_unget(src, c);
    if (digits == 0) {
        return 0;
    }
    *out = value;
    *neg_out = neg;
    return 1;
}

static double scan_scale10(double value, int exp) {
    static const double p10[] = {
        1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
        1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21,
        1e22
    };
    if (exp > 308) {
        exp = 308;
    } else if (exp < -308) {
        exp = -308;
    }
    while (exp > 0) {
        int step = exp > 22 ? 22 : exp;
        value *= p10[step - 1];
        exp -= step;
    }
    while (exp < 0) {
        int step = -exp > 22 ? 22 : -exp;
        value /= p10[step - 1];
        exp += step;
    }
    return value;
}

static int scan_float(scan_src_t *src, int width, double *out) {
    skip_space(src);
    int count = 0;
    int c = scan_get(src);
    if (c == EOF) {
        return 0;
    }
    int neg = 0;
    if (c == '+' || c == '-') {
        neg = c == '-';
        count++;
        c = scan_get(src);
    }
    unsigned long long mant = 0;
    int digits = 0;
    int any = 0;
    int seen_dot = 0;
    int exp10 = 0;
    while (c != EOF && (width == 0 || count < width)) {
        if (c == '.' && !seen_dot) {
            seen_dot = 1;
            count++;
            c = scan_get(src);
            continue;
        }
        if (!is_digit_char(c)) {
            break;
        }
        any = 1;
        int d = c - '0';
        if (digits < 19) {
            mant = mant * 10ULL + (unsigned long long)d;
            digits++;
            if (seen_dot) {
                exp10--;
            }
        } else if (!seen_dot) {
            exp10++;
        }
        count++;
        c = scan_get(src);
    }
    if (!any) {
        scan_unget(src, c);
        return 0;
    }
    if (c == 'e' || c == 'E') {
        int save_count = count;
        count++;
        int ec = scan_get(src);
        int eneg = 0;
        if (ec == '+' || ec == '-') {
            eneg = ec == '-';
            count++;
            ec = scan_get(src);
        }
        int edigits = 0;
        int eval = 0;
        while (ec != EOF && (width == 0 || count < width) &&
               is_digit_char(ec)) {
            if (eval < 10000) {
                eval = eval * 10 + (ec - '0');
            }
            edigits++;
            count++;
            ec = scan_get(src);
        }
        if (edigits > 0) {
            exp10 += eneg ? -eval : eval;
            c = ec;
        } else {
            count = save_count;
            scan_unget(src, ec);
            c = 'e';
        }
    }
    scan_unget(src, c);
    double value = scan_scale10((double)mant, exp10);
    *out = neg ? -value : value;
    return 1;
}

static void store_integer(void *dest, int size, unsigned long long value,
                          int is_signed, int neg) {
    if (!dest) {
        return;
    }
    if (is_signed) {
        long long sv = neg ? -(long long)value : (long long)value;
        switch (size) {
        case -2:
            *(char *)dest = (char)sv;
            break;
        case -1:
            *(short *)dest = (short)sv;
            break;
        case 1:
            *(long *)dest = (long)sv;
            break;
        case 2:
            *(long long *)dest = sv;
            break;
        default:
            *(int *)dest = (int)sv;
            break;
        }
    } else {
        switch (size) {
        case -2:
            *(unsigned char *)dest = (unsigned char)value;
            break;
        case -1:
            *(unsigned short *)dest = (unsigned short)value;
            break;
        case 1:
            *(unsigned long *)dest = (unsigned long)value;
            break;
        case 2:
            *(unsigned long long *)dest = value;
            break;
        default:
            *(unsigned int *)dest = (unsigned int)value;
            break;
        }
    }
}

static int scan_core(scan_src_t *src, const char *fmt, va_list ap) {
    int matches = 0;
    while (*fmt) {
        if (is_space_char((unsigned char)*fmt)) {
            while (is_space_char((unsigned char)*fmt)) {
                fmt++;
            }
            skip_space(src);
            continue;
        }
        if (*fmt != '%') {
            int c = scan_get(src);
            if (c != (unsigned char)*fmt) {
                scan_unget(src, c);
                return matches ? matches : (c == EOF ? EOF : 0);
            }
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            int c = scan_get(src);
            if (c != '%') {
                scan_unget(src, c);
                return matches;
            }
            fmt++;
            continue;
        }
        int suppress = 0;
        if (*fmt == '*') {
            suppress = 1;
            fmt++;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int size = 0;
        if (*fmt == 'h') {
            size = -1;
            fmt++;
            if (*fmt == 'h') {
                size = -2;
                fmt++;
            }
        } else if (*fmt == 'l') {
            size = 1;
            fmt++;
            if (*fmt == 'l') {
                size = 2;
                fmt++;
            }
        } else if (*fmt == 'z' || *fmt == 't' || *fmt == 'j') {
            size = 1;
            fmt++;
        }
        char spec = *fmt ? *fmt++ : 0;
        if (spec == 0) {
            break;
        }
        if (spec == 'n') {
            if (!suppress) {
                void *dest = va_arg(ap, void *);
                if (dest) {
                    *(int *)dest = 0;
                }
            }
            continue;
        }
        if (spec == 'c') {
            int w = width > 0 ? width : 1;
            char *dest = suppress ? 0 : (char *)va_arg(ap, char *);
            int got = 0;
            while (got < w) {
                int c = scan_get(src);
                if (c == EOF) {
                    break;
                }
                if (dest) {
                    dest[got] = (char)c;
                }
                got++;
            }
            if (got == 0) {
                return matches;
            }
            if (!suppress) {
                matches++;
            }
            continue;
        }
        if (spec == 's') {
            skip_space(src);
            char *dest = suppress ? 0 : (char *)va_arg(ap, char *);
            int got = 0;
            int c;
            while (width == 0 || got < width) {
                c = scan_get(src);
                if (c == EOF || is_space_char(c)) {
                    scan_unget(src, c);
                    break;
                }
                if (dest) {
                    dest[got] = (char)c;
                }
                got++;
            }
            if (got == 0) {
                return matches;
            }
            if (dest) {
                dest[got] = 0;
            }
            if (!suppress) {
                matches++;
            }
            continue;
        }
        if (spec == 'e' || spec == 'E' || spec == 'f' || spec == 'F' ||
            spec == 'g' || spec == 'G' || spec == 'a' || spec == 'A') {
            double value = 0.0;
            if (!scan_float(src, width, &value)) {
                return matches ? matches : 0;
            }
            if (!suppress) {
                void *dest = va_arg(ap, void *);
                if (dest) {
                    if (size == 0) {
                        *(float *)dest = (float)value;
                    } else {
                        *(double *)dest = value;
                    }
                }
                matches++;
            }
            continue;
        }
        int is_signed = 0;
        int base = 10;
        switch (spec) {
        case 'd':
            is_signed = 1;
            base = 10;
            break;
        case 'i':
            is_signed = 1;
            base = 0;
            break;
        case 'u':
            base = 10;
            break;
        case 'o':
            base = 8;
            break;
        case 'x':
        case 'X':
        case 'p':
            base = 16;
            break;
        default:
            return matches;
        }
        scan_int_spec_t ispec;
        ispec.base = base;
        ispec.width = width;
        ispec.suppress = suppress;
        ispec.size = size;
        ispec.sign = 0;
        unsigned long long value = 0;
        int neg = 0;
        if (!scan_integer(src, &ispec, &value, &neg)) {
            return matches ? matches : 0;
        }
        if (!suppress) {
            void *dest = va_arg(ap, void *);
            if (spec == 'p') {
                if (dest) {
                    *(void **)dest = (void *)(uintptr_t)value;
                }
            } else {
                store_integer(dest, size, value, is_signed, neg);
            }
            matches++;
        }
    }
    return matches;
}

int vsscanf(const char *restrict s, const char *restrict fmt, va_list ap) {
    scan_str_t ctx;
    ctx.text = s ? s : "";
    ctx.pos = 0;
    scan_src_t src;
    src.get = scan_str_get;
    src.ctx = &ctx;
    src.has_pushback = 0;
    src.pushback = 0;
    return scan_core(&src, fmt, ap);
}

int vfscanf(FILE *restrict f, const char *restrict fmt, va_list ap) {
    scan_src_t src;
    src.get = scan_file_get;
    src.ctx = f;
    src.has_pushback = 0;
    src.pushback = 0;
    return scan_core(&src, fmt, ap);
}

int vscanf(const char *restrict fmt, va_list ap) {
    return vfscanf(stdin, fmt, ap);
}

int sscanf(const char *restrict s, const char *restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int rc = vsscanf(s, fmt, ap);
    va_end(ap);
    return rc;
}

int fscanf(FILE *restrict f, const char *restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int rc = vfscanf(f, fmt, ap);
    va_end(ap);
    return rc;
}

int scanf(const char *restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int rc = vfscanf(stdin, fmt, ap);
    va_end(ap);
    return rc;
}
