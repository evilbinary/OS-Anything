/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Minimal UTF-8 wide-character and C locale surface for the musl port.
 * Full locale data is not shipped; setlocale() reports the C locale and the
 * wide string / multibyte conversion helpers cover the common POSIX calls.
 */

#include <errno.h>
#include <locale.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

size_t wcslen(const wchar_t *s) {
    size_t n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

int wcscmp(const wchar_t *a, const wchar_t *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)*a - (int)*b;
}

int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

wchar_t *wcscpy(wchar_t *dst, const wchar_t *src) {
    wchar_t *out = dst;
    if (!dst) {
        return dst;
    }
    while (src && *src) {
        *dst++ = *src++;
    }
    *dst = 0;
    return out;
}

wchar_t *wcsncpy(wchar_t *dst, const wchar_t *src, size_t n) {
    size_t i = 0;
    for (; i < n && src && src[i]; i++) {
        dst[i] = src[i];
    }
    for (; i < n; i++) {
        dst[i] = 0;
    }
    return dst;
}

wchar_t *wcschr(const wchar_t *s, wchar_t c) {
    if (!s) {
        return 0;
    }
    do {
        if (*s == c) {
            return (wchar_t *)s;
        }
    } while (*s++);
    return 0;
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c) {
    if (!s) {
        return 0;
    }
    const wchar_t *last = 0;
    do {
        if (*s == c) {
            last = s;
        }
    } while (*s++);
    return (wchar_t *)last;
}

wchar_t *wmemcpy(wchar_t *dst, const wchar_t *src, size_t n) {
    for (size_t i = 0; i < n; i++) {
        dst[i] = src[i];
    }
    return dst;
}

wchar_t *wmemmove(wchar_t *dst, const wchar_t *src, size_t n) {
    if (dst < src) {
        for (size_t i = 0; i < n; i++) {
            dst[i] = src[i];
        }
    } else if (dst > src) {
        for (size_t i = n; i > 0; i--) {
            dst[i - 1] = src[i - 1];
        }
    }
    return dst;
}

wchar_t *wmemset(wchar_t *dst, wchar_t c, size_t n) {
    for (size_t i = 0; i < n; i++) {
        dst[i] = c;
    }
    return dst;
}

int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s[i] == c) {
            return (wchar_t *)(s + i);
        }
    }
    return 0;
}

int mbsinit(const mbstate_t *ps) {
    (void)ps;
    return 1;
}

size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps) {
    (void)ps;
    if (!s) {
        return 0;
    }
    if (n == 0) {
        return (size_t)-2;
    }
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80u) {
        if (pwc) {
            *pwc = (wchar_t)c;
        }
        return c ? 1 : 0;
    }
    int need = 0;
    unsigned long cp = 0;
    unsigned long min = 0;
    if ((c & 0xE0u) == 0xC0u) {
        need = 2;
        cp = c & 0x1Fu;
        min = 0x80UL;
    } else if ((c & 0xF0u) == 0xE0u) {
        need = 3;
        cp = c & 0x0Fu;
        min = 0x800UL;
    } else if ((c & 0xF8u) == 0xF0u) {
        need = 4;
        cp = c & 0x07u;
        min = 0x10000UL;
    } else {
        errno = EILSEQ;
        return (size_t)-1;
    }
    if ((size_t)need > n) {
        return (size_t)-2;
    }
    for (int i = 1; i < need; i++) {
        unsigned char cc = (unsigned char)s[i];
        if ((cc & 0xC0u) != 0x80u) {
            errno = EILSEQ;
            return (size_t)-1;
        }
        cp = (cp << 6) | (cc & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFFUL ||
        (cp >= 0xD800UL && cp <= 0xDFFFUL)) {
        errno = EILSEQ;
        return (size_t)-1;
    }
    if (pwc) {
        *pwc = (wchar_t)cp;
    }
    return (size_t)need;
}

size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps) {
    (void)ps;
    if (!s) {
        return 0;
    }
    unsigned long c = (unsigned long)wc;
    if (c < 0x80UL) {
        s[0] = (char)c;
        return 1;
    }
    if (c < 0x800UL) {
        s[0] = (char)(0xC0UL | (c >> 6));
        s[1] = (char)(0x80UL | (c & 0x3FUL));
        return 2;
    }
    if (c < 0x10000UL) {
        if (c >= 0xD800UL && c <= 0xDFFFUL) {
            errno = EILSEQ;
            return (size_t)-1;
        }
        s[0] = (char)(0xE0UL | (c >> 12));
        s[1] = (char)(0x80UL | ((c >> 6) & 0x3FUL));
        s[2] = (char)(0x80UL | (c & 0x3FUL));
        return 3;
    }
    if (c < 0x110000UL) {
        s[0] = (char)(0xF0UL | (c >> 18));
        s[1] = (char)(0x80UL | ((c >> 12) & 0x3FUL));
        s[2] = (char)(0x80UL | ((c >> 6) & 0x3FUL));
        s[3] = (char)(0x80UL | (c & 0x3FUL));
        return 4;
    }
    errno = EILSEQ;
    return (size_t)-1;
}

int mbtowc(wchar_t *pwc, const char *s, size_t n) {
    if (!s) {
        return 0;
    }
    size_t rc = mbrtowc(pwc, s, n, 0);
    if (rc == (size_t)-1 || rc == (size_t)-2) {
        return -1;
    }
    return (int)rc;
}

int mblen(const char *s, size_t n) {
    return mbtowc(0, s, n);
}

wint_t btowc(int c) {
    if (c == EOF || (unsigned char)c >= 0x80u) {
        return WEOF;
    }
    return (wint_t)(unsigned char)c;
}

int wctob(wint_t c) {
    return c < 0x80u ? (int)c : EOF;
}

char *setlocale(int category, const char *locale) {
    (void)category;
    (void)locale;
    static char c_locale[] = "C";
    return c_locale;
}

static struct lconv g_lconv = {
    .decimal_point = (char *)".",
    .thousands_sep = (char *)"",
    .grouping = (char *)"",
    .int_curr_symbol = (char *)"",
    .currency_symbol = (char *)"",
    .mon_decimal_point = (char *)"",
    .mon_thousands_sep = (char *)"",
    .mon_grouping = (char *)"",
    .positive_sign = (char *)"",
    .negative_sign = (char *)"",
    .int_frac_digits = (char)127,
    .frac_digits = (char)127,
    .p_cs_precedes = (char)127,
    .p_sep_by_space = (char)127,
    .n_cs_precedes = (char)127,
    .n_sep_by_space = (char)127,
    .p_sign_posn = (char)127,
    .n_sign_posn = (char)127,
};

struct lconv *localeconv(void) {
    return &g_lconv;
}
