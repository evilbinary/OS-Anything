/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <curses.h>
#include <string.h>

int main(void) {
    const char *version = curses_version();
    oa_puts("[thirdparty-term-test] ");
    oa_puts(version ? version : "missing");
    oa_puts("\n");
    int ok = version && strncmp(version, "ncurses 5.7", 11) == 0;
    if (ok) {
        oa_puts("[thirdparty-term-test] ok\n");
    }
    return ok ? 0 : 1;
}
