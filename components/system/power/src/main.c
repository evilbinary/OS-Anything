/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 power service process.  The protocol and session logic live in
 * services/power; the main loop also refreshes the cached battery/AC sample
 * once per second so status queries stay fresh without client polling.
 */

#include "power_service.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"

#ifndef OA_APP_NAME
#define OA_APP_NAME "power"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT 0
#endif

#define POWER_APP_PREFIX "[" OA_APP_NAME "] "
#define POWER_SAMPLE_MS 1000L

int main(void) {
    int ep = OA_APP_ENDPOINT > 0 ? OA_APP_ENDPOINT : OA_EP_POWER;
    rt_console_puts(POWER_APP_PREFIX "service online\n");
    (void)power_service_init();
    if (oa_service_register(OA_APP_NAME, 1, ep) != 0) {
        rt_console_puts(POWER_APP_PREFIX "service register failed\n");
    }
    long last_sample_ms = rt_monotonic_ms();
    for (;;) {
        oa_ipc_msg_t msg;
        int got = 0;
        while (got < 8 && rt_ipc_try_recv(ep, &msg) == 0) {
            got++;
            msg.code = power_service_handle(&msg);
            msg.label = OA_IPC_OP_REPLY;
            rt_ipc_reply(&msg);
        }
        if (got == 0) {
            rt_sleep_ticks(10);
        }
        long now_ms = rt_monotonic_ms();
        if (last_sample_ms <= 0) {
            last_sample_ms = now_ms;
        } else if (now_ms > 0 && now_ms - last_sample_ms >= POWER_SAMPLE_MS) {
            last_sample_ms = now_ms;
            (void)power_service_poll();
        }
    }
    rt_exit(0);
    return 0;
}
