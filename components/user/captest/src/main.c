/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "mk.h"

int main(void) {
    long nid = mk_notify_create(MK_NOTIFY_RIGHT_SIGNAL | MK_NOTIFY_RIGHT_WAIT);
    if (nid <= 0) {
        mk_console_puts("[captest] create failed\n");
        mk_exit(1);
        return 1;
    }
    long tok = mk_cap_token(MK_CAP_OBJ_NOTIFY, (unsigned int)nid);
    if (tok <= 0) {
        mk_console_puts("[captest] token failed\n");
        mk_exit(1);
        return 1;
    }

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = 1;
    msg.cap = (unsigned int)tok;
    long rc = mk_ipc_send(MK_EP_TEST, &msg);
    if (rc < 0) {
        mk_console_puts("[captest] send failed\n");
        mk_exit(1);
        return 1;
    }

    mk_msg_t recv;
    memset(&recv, 0, sizeof(recv));
    rc = mk_ipc_recv(MK_EP_TEST, &recv);
    if (rc < 0 || recv.cap == 0) {
        mk_console_puts("[captest] recv failed\n");
        mk_exit(1);
        return 1;
    }

    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    rc = mk_cap_inspect(recv.cap, &kind, &object, &rights);
    if (rc != 0 || kind != MK_CAP_OBJ_NOTIFY ||
        object != (unsigned int)nid ||
        (rights & MK_NOTIFY_RIGHT_SIGNAL) == 0) {
        mk_console_puts("[captest] inspect failed\n");
        mk_exit(1);
        return 1;
    }

    rc = mk_notify_signal((long)object, 1UL);
    long bits = mk_notify_try_wait(nid, 1UL);
    if (rc != 0 || bits != 1L) {
        mk_console_puts("[captest] transfer use failed\n");
        mk_exit(1);
        return 1;
    }
    mk_console_puts("[captest] try wait ok\n");
    mk_console_puts("[captest] cap transfer ok\n");

    rc = mk_cap_revoke_token((unsigned int)tok);
    long inspect_rc = mk_cap_inspect(recv.cap, &kind, &object, &rights);
    if (rc == 0 && inspect_rc < 0) {
        mk_console_puts("[captest] revoke cascade ok\n");
    } else {
        mk_console_puts("[captest] revoke cascade failed\n");
    }
    (void)mk_notify_destroy(nid);
    mk_exit(0);
    return 0;
}
