/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 xserver service process.  The window manager/rendering/IPC logic lives
 * in services/xserver; this entry owns the process, registers the xserver
 * service endpoint and runs the receive/reply + poll loop.
 */

#include "mk.h"
#include "xserver_service.h"

int main(void) {
    (void)xserver_service_init();
    if (mk_service_register("xserver", 1, MK_EP_XSERVER) < 0) {
        /* Clients call the granted endpoint directly; registry failure is
         * non-fatal on a profile without a service manager. */
    }
    mk_console_puts("[xserver] xserver online\n");
    for (;;) {
        mk_msg_t msg;
        while (mk_ipc_try_recv(MK_EP_XSERVER, &msg) == 0) {
            (void)xserver_service_handle(&msg);
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
        }
        int active = xserver_service_poll();
        /* Idle at 200 Hz; while pointer input is active poll at 500 Hz so
         * consecutive touchpad reports are not delayed by the idle sleep. */
        mk_sleep_ticks(active ? 2 : 5);
    }
    return 0;
}
