/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Teaching seed entry.  Emits one JSON metrics line so osa run/verify can
 * exercise the component without a scheduler/paging workload.
 */

#include <stdio.h>

#include "hello.h"

int main(void) {
    char buf[64];
    int n = hello_format(buf, sizeof(buf));
    if (n <= 0) {
        printf("{\"component\":\"hello-service\",\"tasks\":1,\"completed\":0}\n");
        return 1;
    }
    printf("{\"component\":\"hello-service\",\"tasks\":1,\"completed\":1,"
           "\"text\":\"%s\"}\n", buf);
    return 0;
}
