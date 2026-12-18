/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Host test for the dev HTTP server's RFC 1321 MD5 helper.
 */

#include <stdio.h>
#include <string.h>

#include "dev_md5.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void digest_hex(const char *text, char out[33]) {
    dev_md5_t ctx;
    unsigned char digest[16];
    dev_md5_init(&ctx);
    dev_md5_update(&ctx, text, (unsigned long)strlen(text));
    dev_md5_final(&ctx, digest);
    dev_md5_hex(digest, out);
}

static void test_vectors(void) {
    char hex[33];
    digest_hex("", hex);
    CHECK(strcmp(hex, "d41d8cd98f00b204e9800998ecf8427e") == 0);
    digest_hex("hello", hex);
    CHECK(strcmp(hex, "5d41402abc4b2a76b9719d911017c592") == 0);
    digest_hex("abc", hex);
    CHECK(strcmp(hex, "900150983cd24fb0d6963f7d28e17f72") == 0);
    digest_hex("The quick brown fox jumps over the lazy dog", hex);
    CHECK(strcmp(hex, "9e107d9d372bb6826bd81d3542a419d6") == 0);
}

static void test_incremental(void) {
    dev_md5_t ctx;
    unsigned char digest[16];
    char hex[33];
    const char *text = "OS-Anything dev server md5 incremental update";
    dev_md5_init(&ctx);
    for (size_t i = 0; i < strlen(text); i++) {
        dev_md5_update(&ctx, text + i, 1);
    }
    dev_md5_final(&ctx, digest);
    dev_md5_hex(digest, hex);
    char whole[33];
    digest_hex(text, whole);
    CHECK(strcmp(hex, whole) == 0);
}

int main(void) {
    test_vectors();
    test_incremental();
    if (failures) {
        printf("dev md5 tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("dev md5 tests: ok\n");
    return 0;
}
