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
    int i = 0;
    if (value < 0) {
        buf[i++] = '-';
        value = -value;
    }
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    oa_write(1, buf, (unsigned long)i);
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
