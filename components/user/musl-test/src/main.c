/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Smoke test for the musl 1.2.5 EL0 port.  All output goes through
 * printf -> musl stdio -> libuser oa_write -> console service.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp_int(const void *a, const void *b) {
    int x = *(const int *)a;
    int y = *(const int *)b;
    return (x > y) - (x < y);
}

int main(void) {
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "str=%s dec=%d hex=0x%x long=%ld",
                     "musl", 42, 0xbeef, 1234567890L);
    printf("[musl-test] snprintf %d %s\n", n, buf);
    printf("[musl-test] string len=%lu cmp=%d find=%s\n",
           (unsigned long)strlen("os-anything"),
           strcmp("a", "b") < 0 ? -1 : 1,
           strstr("microkernel-musl", "musl"));

    char move[16];
    strcpy(move, "abcdef");
    memmove(move + 2, move, 4);
    move[6] = 0;
    printf("[musl-test] memmove=%s memcmp=%d\n", move,
           memcmp("abc", "abc", 3));

    int values[] = {5, 1, 4, 2, 3};
    qsort(values, 5, sizeof(values[0]), cmp_int);
    printf("[musl-test] qsort=%d,%d,%d,%d,%d\n",
           values[0], values[1], values[2], values[3], values[4]);

    char *end = 0;
    long v = strtol("  -0x2a!", &end, 0);
    printf("[musl-test] strtol=%ld end=%s atoi=%d\n", v, end, atoi("123"));

    char *p = malloc(32);
    if (!p) {
        printf("[musl-test] malloc failed\n");
        return 1;
    }
    strcpy(p, "malloc");
    char *q = realloc(p, 64);
    if (!q) {
        printf("[musl-test] realloc failed\n");
        free(p);
        return 1;
    }
    int *z = calloc(8, sizeof(int));
    if (!z) {
        printf("[musl-test] calloc failed\n");
        free(q);
        return 1;
    }
    printf("[musl-test] malloc=%s z=%d\n", q, z[7]);
    free(z);
    free(q);

    printf("[musl-test] ctype %c %c %d %d\n",
           toupper('m'), tolower('U'),
           isalpha('x') != 0, isdigit('7') != 0);
    printf("[musl-test] done\n");
    return 0;
}
