/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "runtime.h"
#include "service_client.h"

int main(void) {
    oa_ipc_msg_t msg;
    static const char online[] = "[clock] microkernel clock online\n";

    rt_console_puts(online);
    oa_service_register("clock", 1, OA_EP_CLOCK);
    for (;;) {
        if (rt_ipc_recv(OA_EP_CLOCK, &msg) < 0) {
            break;
        }
        if (msg.label == OA_IPC_OP_CLOCK_GET) {
            msg.words[0] = (unsigned long)rt_clock_get();
        } else if (msg.label == OA_IPC_OP_CLOCK_SLEEP) {
            rt_sleep(msg.words[0]);
            msg.words[0] = 0;
        } else {
            msg.words[0] = (unsigned long)-1;
        }
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
