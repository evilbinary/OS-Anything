/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 NVMe block service process.  The driver lives in
 * components/drivers/nvme-sc8280xp
 * and is linked into this process with the PCIe2A host; services/block owns
 * the generated device table and the per-client SHM request protocol.
 */

#include "block_service.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"

#include <string.h>

#ifndef OA_APP_NAME
#define OA_APP_NAME "nvme"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT 0
#endif

static void nvme_service_log(const char *text) {
    if (text && text[0]) {
        (void)rt_console_write_async(text, strlen(text));
    }
}

int main(void) {
    char line[160];
    if (block_service_init() != 0) {
        nvme_service_log("[nvme] block init failed\n");
        rt_exit(1);
    }
    int count = block_service_device_count();
    if (count <= 0) {
        nvme_service_log("[nvme] no namespace\n");
        rt_exit(1);
    }
    int has_capacity = 0;
    for (int i = 0; i < count; i++) {
        unsigned long long capacity = block_service_capacity_at(i);
        int n = oa_snprintf(line, sizeof(line),
                            "[nvme] device%u capacity %llu sectors\n",
                            (unsigned)i, capacity);
        if (n > 0) {
            nvme_service_log(line);
        }
        if (capacity != 0) {
            has_capacity = 1;
        }
    }
    if (!has_capacity) {
        nvme_service_log("[nvme] zero capacity\n");
        rt_exit(1);
    }
    int ep = OA_APP_ENDPOINT > 0 ? OA_APP_ENDPOINT : OA_EP_BLOCK;
    if (oa_service_register(OA_APP_NAME, 1, ep) != 0) {
        nvme_service_log("[nvme] service register failed\n");
    }
    nvme_service_log("[nvme] block service online\n");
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
