/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"

int main(void) {
    mk_msg_t msg;
    static const char online[] = "[console] microkernel console online\n";

    mk_debug_write(online, sizeof(online) - 1);
    for (;;) {
        if (mk_ipc_recv(MK_EP_CONSOLE, &msg) < 0) {
            break;
        }
        if (msg.label == MK_OP_CONSOLE_WRITE) {
            unsigned long len = msg.words[0];
            if (len > (MK_MSG_WORDS - 1) * sizeof(unsigned long)) {
                len = (MK_MSG_WORDS - 1) * sizeof(unsigned long);
            }
            mk_debug_write((const char *)&msg.words[1], len);
            msg.label = MK_OP_REPLY;
            msg.words[0] = len;
        } else {
            msg.label = MK_OP_REPLY;
            msg.words[0] = (unsigned long)-1;
        }
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
