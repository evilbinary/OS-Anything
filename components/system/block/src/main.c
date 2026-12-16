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
#include "mk.h"
#include "oa_app_config.generated.h"

#ifndef OA_APP_NAME
#define OA_APP_NAME "block"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT 0
#endif

#define BLOCK_APP_PREFIX "[" OA_APP_NAME "] "

static unsigned long line_text(char *buf, unsigned long pos,
                               const char *text) {
    while (*text && pos + 1 < 64) {
        buf[pos++] = *text++;
    }
    buf[pos] = 0;
    return pos;
}

static unsigned long line_num(char *buf, unsigned long pos,
                              unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos + 1 < 64) {
        buf[pos++] = tmp[--n];
    }
    buf[pos] = 0;
    return pos;
}

static void log_capacity(unsigned long long capacity) {
    char line[64];
    unsigned long n = line_text(line, 0, BLOCK_APP_PREFIX "capacity ");
    n = line_num(line, n, (unsigned long)capacity);
    line_text(line, n, " sectors\n");
    mk_console_puts(line);
}

int main(void) {
    if (OA_APP_ENDPOINT == 0) {
        mk_console_puts(BLOCK_APP_PREFIX "microkernel block service online\n");
    } else {
        mk_console_puts(BLOCK_APP_PREFIX "block service online\n");
    }
    if (block_service_init() != 0) {
        mk_console_puts(BLOCK_APP_PREFIX "virtio-blk init failed\n");
        mk_exit(1);
    }
    int count = block_service_device_count();
    if (count <= 0) {
        mk_console_puts(BLOCK_APP_PREFIX "no block device\n");
        mk_exit(1);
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
        mk_console_puts(BLOCK_APP_PREFIX "no block device\n");
        mk_exit(1);
    }
    int ep = OA_APP_ENDPOINT > 0 ? OA_APP_ENDPOINT : MK_EP_BLOCK;
    if (mk_service_register(OA_APP_NAME, 1, ep) != 0) {
        mk_console_puts(BLOCK_APP_PREFIX "service register failed\n");
    }

    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(ep, &msg) < 0) {
            break;
        }
        msg.code = block_service_handle(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
