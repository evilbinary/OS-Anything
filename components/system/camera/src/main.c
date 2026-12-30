/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 camera service process.  The protocol and session logic live in
 * services/camera; the generated app config supplies this process' service
 * name, endpoint and local camera device table.
 */

#include "camera_service.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"

#ifndef OA_APP_NAME
#define OA_APP_NAME "camera"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT 0
#endif

#define CAMERA_APP_PREFIX "[" OA_APP_NAME "] "

int main(void) {
    int ep = OA_APP_ENDPOINT > 0 ? OA_APP_ENDPOINT : OA_EP_CAMERA;
    rt_console_puts(CAMERA_APP_PREFIX "service online\n");
    (void)camera_service_init();
    if (oa_service_register(OA_APP_NAME, 1, ep) != 0) {
        rt_console_puts(CAMERA_APP_PREFIX "service register failed\n");
    }
    for (;;) {
        oa_ipc_msg_t msg;
        int got = 0;
        while (got < 8 && rt_ipc_try_recv(ep, &msg) == 0) {
            got++;
            msg.code = camera_service_handle(&msg);
            msg.label = OA_IPC_OP_REPLY;
            rt_ipc_reply(&msg);
        }
        if (got == 0) {
            rt_sleep_ticks(2);
        }
    }
    rt_exit(0);
    return 0;
}
