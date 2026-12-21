/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Small libc/math compatibility layer used when the YUI port is linked with
 * the OS-Anything musl subset.  Only the helpers actually needed by YUI/cJSON
 * are provided: strtod, getenv/system stubs and the handful of libm
 * functions used by layout/animation/rendering code.  stdio file calls
 * and sscanf now come from the complete musl port.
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

