/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

static int service_ready(const char *name) {
    for (int i = 0; i < 500; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        mk_clock_rpc(MK_OP_CLOCK_SLEEP, 20);
    }
    return -1;
}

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

    if (service_ready("console") < 0 || service_ready("clock") < 0 ||
        service_ready("vfs") < 0) {
        mk_console_puts("[init] service wait failed\n");
        mk_exit(1);
    }
    mk_console_puts("[init] services ready\n");
    mk_console_puts("[init] starting shell\n");
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SHELL_START;
    mk_ipc_call(MK_EP_SHELL, &msg);
    mk_exit(0);
    return 0;
}
