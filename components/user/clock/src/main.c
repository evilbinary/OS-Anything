/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

int main(void) {
    mk_msg_t msg;
    static const char online[] = "[clock] microkernel clock online\n";

    mk_console_puts(online);
    mk_service_register("clock", 1, MK_EP_CLOCK);
    for (;;) {
        if (mk_ipc_recv(MK_EP_CLOCK, &msg) < 0) {
            break;
        }
        if (msg.label == MK_OP_CLOCK_GET) {
            msg.words[0] = (unsigned long)mk_clock_get();
        } else if (msg.label == MK_OP_CLOCK_SLEEP) {
            mk_sleep(msg.words[0]);
            msg.words[0] = 0;
        } else {
            msg.words[0] = (unsigned long)-1;
        }
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
