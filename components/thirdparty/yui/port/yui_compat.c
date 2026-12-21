/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Small libc/math compatibility layer used when the YUI port is linked with
 * the OS-Anything musl subset.  Only the helpers actually needed by YUI/cJSON
 * are provided: strtod, a small sscanf, getenv/system stubs and the handful
 * of libm functions used by layout/animation/rendering code.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "libuser.h"

#define YUI_PI 3.14159265358979323846
#define YUI_LN2 0.69314718055994530942

static int compat_space(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
           c == '\v';
}

static int compat_digit(int c) {
    return c >= '0' && c <= '9';
}

static int compat_hex(int c) {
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

char *getenv(const char *name) {
    (void)name;
    return NULL;
}

int system(const char *command) {
    (void)command;
    return -1;
}

double strtod(const char *nptr, char **endptr) {
    const char *p = nptr;
    while (compat_space((unsigned char)*p)) {
        p++;
    }
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        p++;
    } else if (*p == '+') {
        p++;
    }
    double value = 0.0;
    int digits = 0;
    while (compat_digit((unsigned char)*p)) {
        value = value * 10.0 + (double)(*p - '0');
        p++;
        digits++;
    }
    if (*p == '.') {
        double frac = 0.1;
        p++;
        while (compat_digit((unsigned char)*p)) {
            value += (double)(*p - '0') * frac;
            frac *= 0.1;
            p++;
            digits++;
        }
    }
    if (digits == 0) {
        if (endptr) {
            *endptr = (char *)nptr;
        }
        return 0.0;
    }
    if (*p == 'e' || *p == 'E') {
        const char *exp_start = p;
        p++;
        int esign = 1;
        if (*p == '-') {
            esign = -1;
            p++;
        } else if (*p == '+') {
            p++;
        }
        int exp = 0;
        int edigits = 0;
        while (compat_digit((unsigned char)*p)) {
            exp = exp * 10 + (*p - '0');
            p++;
            edigits++;
        }
        if (edigits == 0) {
            p = exp_start;
        } else {
            int e = exp * esign;
            while (e > 0) {
                value *= 10.0;
                e--;
            }
            while (e < 0) {
                value /= 10.0;
                e++;
            }
        }
    }
    if (endptr) {
        *endptr = (char *)p;
    }
    return value * (double)sign;
}

int sscanf(const char *str, const char *format, ...) {
    const char *in = str;
    const char *fmt = format;
    va_list ap;
    int assigned = 0;
    va_start(ap, format);
    while (*fmt) {
        if (compat_space((unsigned char)*fmt)) {
            while (compat_space((unsigned char)*in)) {
                in++;
            }
            while (compat_space((unsigned char)*fmt)) {
                fmt++;
            }
            continue;
        }
        if (*fmt != '%') {
            if (*in != *fmt) {
                break;
            }
            in++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            if (*in != '%') {
                break;
            }
            in++;
            fmt++;
            continue;
        }
        int width = 0;
        while (compat_digit((unsigned char)*fmt)) {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int length = 0;
        if (*fmt == 'h') {
            if (fmt[1] == 'h') {
                length = 2;
                fmt += 2;
            } else {
                length = 1;
                fmt++;
            }
        } else if (*fmt == 'l') {
            length = 3;
            fmt++;
        }
        char conv = *fmt;
        if (!conv) {
            break;
        }
        fmt++;
        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' ||
            conv == 'X') {
            while (compat_space((unsigned char)*in)) {
                in++;
            }
            const char *start = in;
            int base = (conv == 'x' || conv == 'X') ? 16 : 10;
            int sign = 1;
            if (*in == '-') {
                sign = -1;
                in++;
            } else if (*in == '+') {
                in++;
            }
            if (base == 16 && in[0] == '0' && (in[1] == 'x' || in[1] == 'X')) {
                in += 2;
            }
            unsigned long value = 0;
            int count = 0;
            while (*in && (width == 0 || count < width)) {
                int d = (base == 16) ? compat_hex((unsigned char)*in)
                                     : (*in >= '0' && *in <= '9' ? *in - '0' : -1);
                if (d < 0 || d >= base) {
                    break;
                }
                value = value * (unsigned long)base + (unsigned long)d;
                in++;
                count++;
            }
            if (count == 0) {
                in = start;
                break;
            }
            long signed_value = (long)value * sign;
            if (length == 2) {
                *va_arg(ap, unsigned char *) = (unsigned char)signed_value;
            } else if (length == 1) {
                *va_arg(ap, unsigned short *) = (unsigned short)signed_value;
            } else if (length == 3) {
                *va_arg(ap, long *) = signed_value;
            } else if (conv == 'x' || conv == 'X' || conv == 'u') {
                *va_arg(ap, unsigned int *) = (unsigned int)signed_value;
            } else {
                *va_arg(ap, int *) = (int)signed_value;
            }
            assigned++;
        } else if (conv == 'f' || conv == 'e' || conv == 'g' || conv == 'E' ||
                   conv == 'G') {
            while (compat_space((unsigned char)*in)) {
                in++;
            }
            char *end = NULL;
            double value = strtod(in, &end);
            if (end == in) {
                break;
            }
            in = end;
            if (length == 3 || conv == 'g' || conv == 'G') {
                *va_arg(ap, double *) = value;
            } else {
                *va_arg(ap, float *) = (float)value;
            }
            assigned++;
        } else if (conv == 's') {
            while (compat_space((unsigned char)*in)) {
                in++;
            }
            if (!*in) {
                break;
            }
            char *out = va_arg(ap, char *);
            int count = 0;
            while (*in && !compat_space((unsigned char)*in) &&
                   (width == 0 || count < width)) {
                *out++ = *in++;
                count++;
            }
            *out = 0;
            assigned++;
        } else {
            break;
        }
    }
    va_end(ap);
    return assigned;
}

/* ---- libm subset ------------------------------------------------------- */

__attribute__((__weak__))
double fabs(double x) {
    return x < 0.0 ? -x : x;
}

__attribute__((__weak__))
float fabsf(float x) {
    return x < 0.0f ? -x : x;
}

__attribute__((__weak__))
double fmax(double a, double b) {
    return a > b ? a : b;
}

__attribute__((__weak__))
double fmin(double a, double b) {
    return a < b ? a : b;
}

__attribute__((__weak__))
float fmaxf(float a, float b) {
    return a > b ? a : b;
}

__attribute__((__weak__))
float fminf(float a, float b) {
    return a < b ? a : b;
}

__attribute__((__weak__))
double floor(double x) {
    long long i = (long long)x;
    double d = (double)i;
    return (x < d) ? d - 1.0 : d;
}

__attribute__((__weak__))
float floorf(float x) {
    return (float)floor((double)x);
}

__attribute__((__weak__))
double ceil(double x) {
    long long i = (long long)x;
    double d = (double)i;
    return (x > d) ? d + 1.0 : d;
}

__attribute__((__weak__))
float ceilf(float x) {
    return (float)ceil((double)x);
}

__attribute__((__weak__))
float roundf(float x) {
    return x >= 0.0f ? (float)(long long)(x + 0.5f)
                     : (float)(long long)(x - 0.5f);
}

__attribute__((__weak__))
double sqrt(double x) {
    if (x <= 0.0) {
        return 0.0;
    }
    double g = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 32; i++) {
        g = 0.5 * (g + x / g);
    }
    return g;
}

__attribute__((__weak__))
float sqrtf(float x) {
    return (float)sqrt((double)x);
}

static double reduce_angle(double x) {
    double two_pi = 2.0 * YUI_PI;
    if (x > YUI_PI || x < -YUI_PI) {
        double n = floor((x + YUI_PI) / two_pi);
        x -= n * two_pi;
    }
    return x;
}

__attribute__((__weak__))
double sin(double x) {
    x = reduce_angle(x);
    double x2 = x * x;
    double term = x;
    double sum = term;
    for (int i = 1; i <= 9; i++) {
        term *= -x2 / (double)((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}

__attribute__((__weak__))
double cos(double x) {
    x = reduce_angle(x);
    double x2 = x * x;
    double term = 1.0;
    double sum = term;
    for (int i = 1; i <= 9; i++) {
        term *= -x2 / (double)((2 * i - 1) * (2 * i));
        sum += term;
    }
    return sum;
}

__attribute__((__weak__))
float sinf(float x) {
    return (float)sin((double)x);
}

__attribute__((__weak__))
float cosf(float x) {
    return (float)cos((double)x);
}

__attribute__((__weak__))
double exp(double x) {
    if (x > 20.0) {
        x = 20.0;
    } else if (x < -20.0) {
        x = -20.0;
    }
    int k = (int)(x / YUI_LN2);
    double r = x - (double)k * YUI_LN2;
    double term = 1.0;
    double sum = 1.0;
    for (int i = 1; i <= 12; i++) {
        term *= r / (double)i;
        sum += term;
    }
    while (k > 0) {
        sum *= 2.0;
        k--;
    }
    while (k < 0) {
        sum *= 0.5;
        k++;
    }
    return sum;
}

__attribute__((__weak__))
double log(double x) {
    if (x <= 0.0) {
        return 0.0;
    }
    int k = 0;
    while (x > 1.41421356237) {
        x *= 0.5;
        k++;
    }
    while (x < 0.70710678118) {
        x *= 2.0;
        k--;
    }
    double y = (x - 1.0) / (x + 1.0);
    double y2 = y * y;
    double term = y;
    double sum = 0.0;
    for (int i = 1; i <= 15; i += 2) {
        sum += term / (double)i;
        term *= y2;
    }
    return 2.0 * sum + (double)k * YUI_LN2;
}

__attribute__((__weak__))
double pow(double x, double y) {
    if (y == 0.0) {
        return 1.0;
    }
    if (x == 0.0) {
        return 0.0;
    }
    long long iy = (long long)y;
    if ((double)iy == y && iy > -64 && iy < 64) {
        double result = 1.0;
        double base = x;
        int neg = iy < 0;
        unsigned long n = (unsigned long)(neg ? -iy : iy);
        while (n > 0) {
            if (n & 1UL) {
                result *= base;
            }
            base *= base;
            n >>= 1;
        }
        return neg ? 1.0 / result : result;
    }
    if (x < 0.0) {
        return 0.0;
    }
    return exp(y * log(x));
}

/* ---- minimal stdio file wrappers for layer/theme JSON loading ----------- */

typedef struct {
    int fd;
    int eof;
} yui_file_t;

FILE *fopen(const char *path, const char *mode) {
    if (!path) {
        return NULL;
    }
    int flags = OA_O_RDONLY;
    if (mode) {
        if (mode[0] == 'w') {
            flags = OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC;
        } else if (mode[0] == 'a') {
            flags = OA_O_WRONLY | OA_O_CREAT;
        } else if (mode[0] == 'r' && mode[1] == '+') {
            flags = OA_O_RDWR;
        }
    }
    int fd = (int)oa_open(path, flags, 0644);
    if (fd < 0) {
        return NULL;
    }
    yui_file_t *f = (yui_file_t *)malloc(sizeof(yui_file_t));
    if (!f) {
        oa_close(fd);
        return NULL;
    }
    f->fd = fd;
    f->eof = 0;
    return (FILE *)f;
}

int fclose(FILE *stream) {
    if (!stream) {
        return EOF;
    }
    yui_file_t *f = (yui_file_t *)stream;
    oa_close(f->fd);
    free(f);
    return 0;
}

int fseek(FILE *stream, long offset, int whence) {
    if (!stream) {
        return -1;
    }
    yui_file_t *f = (yui_file_t *)stream;
    int w = (whence == SEEK_END) ? 2 : (whence == SEEK_CUR ? 1 : 0);
    long rc = oa_lseek(f->fd, offset, w);
    if (rc >= 0) {
        f->eof = 0;
        return 0;
    }
    return -1;
}

long ftell(FILE *stream) {
    if (!stream) {
        return -1;
    }
    yui_file_t *f = (yui_file_t *)stream;
    return oa_lseek(f->fd, 0, 1);
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    if (!stream || !ptr || size == 0 || nmemb == 0) {
        return 0;
    }
    yui_file_t *f = (yui_file_t *)stream;
    unsigned long want = (unsigned long)(size * nmemb);
    unsigned char *out = (unsigned char *)ptr;
    unsigned long done = 0;
    while (done < want) {
        long n = oa_read(f->fd, out + done, (long)(want - done));
        if (n <= 0) {
            f->eof = 1;
            break;
        }
        done += (unsigned long)n;
    }
    return (size_t)(done / (unsigned long)size);
}
