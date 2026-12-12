/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

int main(void) {
    mk_console_puts("[hello] spawned task running\n");
    mk_exit(0);
    return 0;
}
