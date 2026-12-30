/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service process.  The protocol and multi-device logic live in
 * services/block; the generated app config supplies this process' service
 * name, endpoint and local device_id table.
 */

#include "block_service.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"

#ifndef OA_APP_NAME
#define OA_APP_NAME "block"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT 0
#endif

#define BLOCK_APP_PREFIX "[" OA_APP_NAME "] "

static void log_capacity(unsigned long long capacity) {
    char line[64];
    oa_snprintf(line, sizeof(line),
                BLOCK_APP_PREFIX "capacity %lu sectors\n",
                (unsigned long)capacity);
    rt_console_puts(line);
}

int main(void) {
    if (OA_APP_ENDPOINT == 0) {
        rt_console_puts(BLOCK_APP_PREFIX "microkernel block service online\n");
    } else {
        rt_console_puts(BLOCK_APP_PREFIX "block service online\n");
    }
    if (block_service_init() != 0) {
        rt_console_puts(BLOCK_APP_PREFIX "virtio-blk init failed\n");
        rt_exit(1);
    }
    int count = block_service_device_count();
    if (count <= 0) {
        rt_console_puts(BLOCK_APP_PREFIX "no block device\n");
        rt_exit(1);
    }
    int has_capacity = 0;
    for (int i = 0; i < count; i++) {
        unsigned long long capacity = block_service_capacity_at(i);
        log_capacity(capacity);
        if (capacity != 0) {
            has_capacity = 1;
        }
    }
    if (!has_capacity) {
        rt_console_puts(BLOCK_APP_PREFIX "no block device\n");
        rt_exit(1);
    }
    int ep = OA_APP_ENDPOINT > 0 ? OA_APP_ENDPOINT : OA_EP_BLOCK;
    if (oa_service_register(OA_APP_NAME, 1, ep) != 0) {
        rt_console_puts(BLOCK_APP_PREFIX "service register failed\n");
    }

    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(ep, &msg) < 0) {
            break;
        }
        msg.code = block_service_handle(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
