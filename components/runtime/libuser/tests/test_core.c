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

/* libuser core uses oa_write for puts/put_num; provide a test sink. */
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

int main(void) {
    test_string();
    test_puts();
    test_split();
    test_path();
    if (failures) {
        printf("libuser core tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("libuser core tests: ok\n");
    return 0;
}
