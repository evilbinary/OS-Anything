/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * libuser core.  This file only contains backend-independent helpers;
 * backend implementations provide the remaining oa_* symbols directly.
 */

#include "libuser.h"
#include <stdarg.h>

#if defined(__arm__) && !defined(__aarch64__)
/* ARM EABI compiler helper entry points used for word-aligned copies/clears
 * in user images that do not link runtime-c. */
void *memcpy(void *dst, const void *src, unsigned long n);
void *memmove(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

void __aeabi_memcpy(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}
void __aeabi_memcpy4(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}
void __aeabi_memcpy8(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}
void __aeabi_memmove(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}
void __aeabi_memmove4(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}
void __aeabi_memmove8(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}
void __aeabi_memset(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}
void __aeabi_memset4(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}
void __aeabi_memset8(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}
void __aeabi_memclr(void *dest, unsigned long n) {
    memset(dest, 0, n);
}
void __aeabi_memclr4(void *dest, unsigned long n) {
    memset(dest, 0, n);
}
void __aeabi_memclr8(void *dest, unsigned long n) {
    memset(dest, 0, n);
}
#endif

unsigned long oa_strlen(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

int oa_str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

void oa_puts(const char *s) {
    oa_write(1, s, oa_strlen(s));
}

void oa_put_num(long value) {
    char buf[24];
    int n = oa_snprintf(buf, sizeof(buf), "%ld", value);
    oa_write(1, buf, (unsigned long)n);
}

static void oa_copy_uts_field(char *dst, unsigned long cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    unsigned long i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

int oa_uname(oa_utsname_t *out) {
    if (!out) {
        return -22;
    }
#if defined(__x86_64__) || defined(_M_X64)
    const char *machine = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    const char *machine = "aarch64";
#elif defined(__arm__) || defined(_M_ARM)
    const char *machine = "armv7l";
#elif defined(__i386__) || defined(_M_IX86)
    const char *machine = "i686";
#elif defined(__wasm32__) || defined(__wasm__)
    const char *machine = "wasm32";
#elif defined(__riscv) && __riscv_xlen == 64
    const char *machine = "riscv64";
#elif defined(__xtensa__)
    const char *machine = "xtensa";
#else
    const char *machine = "unknown";
#endif
    oa_copy_uts_field(out->sysname, sizeof(out->sysname), "OS-Anything");
    oa_copy_uts_field(out->nodename, sizeof(out->nodename), "oa");
    oa_copy_uts_field(out->release, sizeof(out->release), "0.1");
    oa_copy_uts_field(out->version, sizeof(out->version), "0.1");
    oa_copy_uts_field(out->machine, sizeof(out->machine), machine);
    return 0;
}

int oa_split_line(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        if (argc >= max) {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
        }
    }
    if (argc < max) {
        argv[argc] = 0;
    }
    return argc;
}

typedef struct {
    char *buf;
    unsigned long cap;
    unsigned long len;
} oa_fmt_buf_t;

static void oa_fmt_putc(oa_fmt_buf_t *out, char c) {
    if (out->len < out->cap) {
        out->buf[out->len] = c;
    }
    out->len++;
}

static void oa_fmt_puts(oa_fmt_buf_t *out, const char *text) {
    if (!text) {
        text = "(null)";
    }
    while (*text) {
        oa_fmt_putc(out, *text++);
    }
}

static void oa_fmt_number(oa_fmt_buf_t *out, unsigned long long value,
                          unsigned int base, int upper, int negative,
                          int width, char pad) {
    char tmp[32];
    int n = 0;
    unsigned long long v = value;
    if (upper) {
        static const char hex[] = "0123456789ABCDEF";
        if (v == 0) {
            tmp[n++] = '0';
        }
        while (v > 0 && n < (int)sizeof(tmp)) {
            tmp[n++] = hex[v % base];
            v /= base;
        }
    } else {
        static const char hex[] = "0123456789abcdef";
        if (v == 0) {
            tmp[n++] = '0';
        }
        while (v > 0 && n < (int)sizeof(tmp)) {
            tmp[n++] = hex[v % base];
            v /= base;
        }
    }
    int total = n + (negative ? 1 : 0);
    int padding = width > total ? width - total : 0;
    if (pad == '0' && negative) {
        oa_fmt_putc(out, '-');
    }
    if (pad == ' ') {
        for (int i = 0; i < padding; i++) {
            oa_fmt_putc(out, ' ');
        }
    }
    if (pad == '0') {
        for (int i = 0; i < padding; i++) {
            oa_fmt_putc(out, '0');
        }
    } else if (negative) {
        oa_fmt_putc(out, '-');
    }
    while (n > 0) {
        oa_fmt_putc(out, tmp[--n]);
    }
}

static int oa_vformat(char *buf, unsigned long size, const char *fmt,
                      va_list args) {
    oa_fmt_buf_t out = {buf, size > 0 ? size - 1 : 0, 0};
    if (!fmt) {
        fmt = "";
    }
    while (*fmt) {
        if (*fmt != '%') {
            oa_fmt_putc(&out, *fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int long_count = 0;
        while (*fmt == 'l') {
            long_count++;
            fmt++;
        }
        char spec = *fmt ? *fmt++ : 0;
        if (spec == '%') {
            oa_fmt_putc(&out, '%');
        } else if (spec == 'c') {
            oa_fmt_putc(&out, (char)va_arg(args, int));
        } else if (spec == 's') {
            const char *text = va_arg(args, const char *);
            if (!text) {
                text = "(null)";
            }
            unsigned long len = oa_strlen(text);
            unsigned long padn =
                width > 0 && (unsigned long)width > len
                    ? (unsigned long)width - len
                    : 0;
            for (unsigned long i = 0; i < padn; i++) {
                oa_fmt_putc(&out, ' ');
            }
            oa_fmt_puts(&out, text);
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
            oa_fmt_number(&out, mag, 10, 0, negative, width, pad);
        } else if (spec == 'u' || spec == 'x' || spec == 'X') {
            unsigned long long value;
            if (long_count >= 2) {
                value = va_arg(args, unsigned long long);
            } else if (long_count == 1) {
                value = va_arg(args, unsigned long);
            } else {
                value = va_arg(args, unsigned int);
            }
            unsigned int base = spec == 'u' ? 10U : 16U;
            oa_fmt_number(&out, value, base, spec == 'X', 0, width, pad);
        } else if (spec == 'p') {
            unsigned long value = (unsigned long)va_arg(args, void *);
            oa_fmt_puts(&out, "0x");
            oa_fmt_number(&out, value, 16, 0, 0, 0, ' ');
        } else {
            oa_fmt_putc(&out, '%');
            if (spec) {
                oa_fmt_putc(&out, spec);
            }
        }
    }
    if (size > 0) {
        unsigned long end = out.len < out.cap ? out.len : out.cap;
        buf[end] = 0;
        return (int)end;
    }
    return 0;
}

int oa_snprintf(char *buf, unsigned long size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = oa_vformat(buf, size, fmt, args);
    va_end(args);
    return n;
}

int oa_printf(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = oa_vformat(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n > 0) {
        unsigned long len = (unsigned long)n;
        if (len >= sizeof(buf)) {
            len = sizeof(buf) - 1;
        }
        (void)oa_write(1, buf, len);
    }
    return n;
}

long oa_active_user(char *buf, unsigned long cap) {
    if (!buf || cap < 2) {
        return -1;
    }
    long fd = oa_open("/etc/active-user", OA_O_RDONLY, 0);
    if (fd < 0) {
        buf[0] = 0;
        return -1;
    }
    long n = oa_read(fd, buf, cap - 1);
    (void)oa_close(fd);
    if (n <= 0) {
        buf[0] = 0;
        return -1;
    }
    unsigned long len = (unsigned long)n;
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                       buf[len - 1] == ' ' || buf[len - 1] == '\t')) {
        len--;
    }
    unsigned long start = 0;
    while (start < len && (buf[start] == ' ' || buf[start] == '\t')) {
        start++;
    }
    if (start > 0) {
        unsigned long out = 0;
        while (start < len) {
            buf[out++] = buf[start++];
        }
        len = out;
    }
    buf[len] = 0;
    if (len == 0) {
        buf[0] = 0;
        return -1;
    }
    for (unsigned long i = 0; i < len; i++) {
        char c = buf[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                 c == '.';
        if (!ok) {
            buf[0] = 0;
            return -1;
        }
    }
    return (long)len;
}

int oa_user_home_path(char *out, unsigned long cap, const char *file) {
    if (!out || cap == 0 || !file || !file[0]) {
        return -1;
    }
    char name[48];
    if (oa_active_user(name, sizeof(name)) < 0) {
        out[0] = 0;
        return -1;
    }
    unsigned long pos = 0;
    const char *prefix = "/users/";
    for (unsigned long i = 0; prefix[i]; i++) {
        if (pos + 1 >= cap) {
            out[0] = 0;
            return -1;
        }
        out[pos++] = prefix[i];
    }
    for (unsigned long i = 0; name[i]; i++) {
        if (pos + 1 >= cap) {
            out[0] = 0;
            return -1;
        }
        out[pos++] = name[i];
    }
    if (pos + 1 >= cap) {
        out[0] = 0;
        return -1;
    }
    out[pos++] = '/';
    for (unsigned long i = 0; file[i]; i++) {
        if (pos + 1 >= cap) {
            out[0] = 0;
            return -1;
        }
        out[pos++] = file[i];
    }
    out[pos] = 0;
    return 0;
}

void oa_make_path(char *out, unsigned long size, const char *name) {
    unsigned long i = 0;
    if (name[0] == '/') {
        while (name[i] && i + 1 < size) {
            out[i] = name[i];
            i++;
        }
        out[i] = 0;
        return;
    }
    const char *prefix = "/ext2/";
    unsigned long p = 0;
    while (prefix[p] && p + 1 < size) {
        out[p] = prefix[p];
        p++;
    }
    while (name[i] && p + 1 < size) {
        out[p] = name[i];
        p++;
        i++;
    }
    out[p] = 0;
}
