/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

int main(void) {
    mk_console_puts("[init] microkernel service manager\n");
    mk_console_puts("[init] console ipc online\n");

    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    mk_console_puts("[init] clock ticks ");
    mk_print_u((unsigned long)ticks);
    mk_console_puts("\n");

    long slept = mk_clock_rpc(MK_OP_CLOCK_SLEEP, 100);
    if (slept == 0) {
        mk_console_puts("[init] clock sleep ok\n");
    }

    mk_console_puts("[init] ipc call/reply ok\n");
    mk_console_puts("[init] init exiting\n");
    mk_exit(0);
    return 0;
}
