/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 */

#include <stdio.h>
#include <string.h>

#include "hello.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    char buf[64];
    int n = hello_format(buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strcmp(buf, "hello from hello.v1") == 0);

    char small[8];
    n = hello_format(small, sizeof(small));
    CHECK(n == 7);
    CHECK(strcmp(small, "hello f") == 0);

    CHECK(hello_format(0, 8) == HELLO_EINVAL);
    CHECK(hello_format(buf, 0) == HELLO_EINVAL);

    if (failures) {
        printf("hello-service tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("hello-service tests: ok\n");
    return 0;
}
