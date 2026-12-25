/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Host tests for libuser core (backend-independent helpers).
 */

#include <stdio.h>
#include <string.h>

#include "libuser.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static char g_out[256];
static unsigned long g_out_len;

/* libuser core uses oa_write, and the active-user helpers use basic file
 * backend entry points; provide small in-memory test stubs. */
static const char g_active_user_file[] = "evil\n";

long oa_write(int fd, const void *buf, unsigned long len) {
    (void)fd;
    if (g_out_len + len >= sizeof(g_out)) {
        return -1;
    }
    memcpy(g_out + g_out_len, buf, len);
    g_out_len += len;
    g_out[g_out_len] = 0;
    return (long)len;
}

long oa_open(const char *path, int flags, int mode) {
    (void)flags;
    (void)mode;
    if (path && strcmp(path, "/etc/active-user") == 0) {
        return 7;
    }
    return -1;
}

long oa_read(int fd, void *buf, unsigned long len) {
    if (fd != 7 || !buf || len == 0) {
        return -1;
    }
    unsigned long n = sizeof(g_active_user_file) - 1;
    if (n > len) {
        n = len;
    }
    memcpy(buf, g_active_user_file, n);
    return (long)n;
}

long oa_close(int fd) {
    (void)fd;
    return 0;
}

static void reset_out(void) {
    g_out_len = 0;
    g_out[0] = 0;
}

static void test_string(void) {
    CHECK(oa_strlen("") == 0);
    CHECK(oa_strlen("abc") == 3);
    CHECK(oa_str_eq("abc", "abc") == 1);
    CHECK(oa_str_eq("abc", "abd") == 0);
    CHECK(oa_str_eq("abc", "ab") == 0);
}

static void test_puts(void) {
    reset_out();
    oa_puts("hello");
    CHECK(strcmp(g_out, "hello") == 0);

    reset_out();
    oa_put_num(0);
    oa_puts(" ");
    oa_put_num(123);
    oa_puts(" ");
    oa_put_num(-45);
    CHECK(strcmp(g_out, "0 123 -45") == 0);
}

static void test_format(void) {
    char buf[64];
    int n = oa_snprintf(buf, sizeof(buf), "%s %u %d %c %%", "ok", 42u, -7, 'z');
    CHECK(n == 12);
    CHECK(strcmp(buf, "ok 42 -7 z %") == 0);

    n = oa_snprintf(buf, sizeof(buf), "%02x %X %lu %llu",
                    (unsigned int)0x0a, (unsigned int)0xbeef,
                    123456789UL, 0x123456789abcULL);
    CHECK(strcmp(buf, "0a BEEF 123456789 20015998343868") == 0);
    CHECK(n == (int)strlen(buf));

    n = oa_snprintf(buf, sizeof(buf), "%5u|%05d|%ld", 7u, -12, -345L);
    CHECK(strcmp(buf, "    7|-0012|-345") == 0);
    CHECK(n == (int)strlen(buf));

    n = oa_snprintf(buf, sizeof(buf), "%s %p", (const char *)0, (void *)0);
    CHECK(strcmp(buf, "(null) 0x0") == 0);

    char small[5];
    memset(small, 'x', sizeof(small));
    n = oa_snprintf(small, sizeof(small), "abcdefgh");
    CHECK(n == 4);
    CHECK(strcmp(small, "abcd") == 0);
    CHECK(small[4] == 0);

    small[0] = 'z';
    n = oa_snprintf(small, 0, "abc");
    CHECK(n == 0);
    CHECK(small[0] == 'z');
}

static void test_printf(void) {
    reset_out();
    int n = oa_printf("[%d:%s]", 7, "x");
    CHECK(n == 5);
    CHECK(strcmp(g_out, "[7:x]") == 0);

    reset_out();
    n = oa_printf("%08x", 0x1a2bU);
    CHECK(n == 8);
    CHECK(strcmp(g_out, "00001a2b") == 0);
}

static void test_split(void) {
    char line[] = "  ls   /tmp  ";
    char *argv[8];
    int argc = oa_split_line(line, argv, 8);
    CHECK(argc == 2);
    CHECK(strcmp(argv[0], "ls") == 0);
    CHECK(strcmp(argv[1], "/tmp") == 0);
    CHECK(argv[2] == 0);

    char one[] = "echo";
    argc = oa_split_line(one, argv, 1);
    CHECK(argc == 1);
    CHECK(strcmp(argv[0], "echo") == 0);
}

static void test_path(void) {
    char out[64];
    oa_make_path(out, sizeof(out), "/etc/version");
    CHECK(strcmp(out, "/etc/version") == 0);

    oa_make_path(out, sizeof(out), "hello.txt");
    CHECK(strcmp(out, "/ext2/hello.txt") == 0);

    oa_make_path(out, sizeof(out), "");
    CHECK(strcmp(out, "/ext2/") == 0);
}

static void test_active_user(void) {
    char user[32];
    CHECK(oa_active_user(user, sizeof(user)) == 4);
    CHECK(strcmp(user, "evil") == 0);
    char path[64];
    CHECK(oa_user_home_path(path, sizeof(path),
                            "yui-shell-config.json") == 0);
    CHECK(strcmp(path, "/users/evil/yui-shell-config.json") == 0);
    CHECK(oa_user_home_path(path, 8, "x") != 0);
}

int main(void) {
    test_string();
    test_puts();
    test_format();
    test_printf();
    test_split();
    test_path();
    test_active_user();
    if (failures) {
        printf("libuser core tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("libuser core tests: ok\n");
    return 0;
}
