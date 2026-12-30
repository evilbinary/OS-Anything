/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runs the selected LTP open_posix_testsuite conformance cases that cover
 * the musl time API.  The test bodies are kept verbatim (with their original
 * Intel/LTP copyright headers) under this directory; only the entry symbol is
 * renamed per translation unit so one EL0 test image can execute all of them.
 */

#include <stdio.h>

#define test_main ltp_time_1_1
#include "time_1-1.c"
#undef test_main

#define test_main ltp_difftime_1_1
#include "difftime_1-1.c"
#undef test_main

#define test_main ltp_gmtime_1_1
#include "gmtime_1-1.c"
#undef test_main

#define test_main ltp_gmtime_2_1
#include "gmtime_2-1.c"
#undef test_main

#define test_main ltp_localtime_1_1
#include "localtime_1-1.c"
#undef test_main

#define test_main ltp_mktime_1_1
#include "mktime_1-1.c"
#undef test_main

#define test_main ltp_asctime_1_1
#include "asctime_1-1.c"
#undef test_main

#define test_main ltp_ctime_1_1
#include "ctime_1-1.c"
#undef test_main

typedef int (*ltp_test_fn)(int argc, char **argv);

static int run_case(const char *name, ltp_test_fn fn) {
    int rc = fn(0, NULL);
    printf("[ltp-posix-time] %s %s\n", name, rc == PTS_PASS ? "ok" : "fail");
    return rc == PTS_PASS;
}

void musl_run_ltp_posix_time_tests(void) {
    printf("[ltp-posix-time] start\n");
    (void)run_case("time/1-1", ltp_time_1_1);
    (void)run_case("difftime/1-1", ltp_difftime_1_1);
    (void)run_case("gmtime/1-1", ltp_gmtime_1_1);
    (void)run_case("gmtime/2-1", ltp_gmtime_2_1);
    (void)run_case("localtime/1-1", ltp_localtime_1_1);
    (void)run_case("mktime/1-1", ltp_mktime_1_1);
    (void)run_case("asctime/1-1", ltp_asctime_1_1);
    (void)run_case("ctime/1-1", ltp_ctime_1_1);
    printf("[ltp-posix-time] done\n");
}
