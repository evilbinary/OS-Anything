/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block device process.  The protocol and multi-device dispatch live in
 * services/block; this file owns the generated endpoint, service name,
 * logging and recv/reply loop.
 */

#include "block_service.h"
#include "mk.h"

#ifndef OA_APP_ID
#define OA_APP_ID "block"
#endif
#ifndef OA_APP_ENDPOINT
#define OA_APP_ENDPOINT MK_EP_BLOCK
#endif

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
    char tmp[24];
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

int main(void) {
    mk_console_puts("[block] microkernel block service online\n");
    if (block_service_init() != 0) {
        mk_console_puts("[block] block device init failed\n");
        mk_exit(1);
    }
    int count = block_service_device_count();
    unsigned long long capacity = block_service_capacity(0);
    char line[96];
    unsigned long n = line_text(line, 0, "[block] capacity ");
    n = line_num(line, n, (unsigned long)capacity);
    line_text(line, n, " sectors\n");
    mk_console_puts(line);
    for (int i = 1; i < count; i++) {
        const char *name = block_service_device_name(i);
        n = line_text(line, 0, "[block] device ");
        if (name) {
            n = line_text(line, n, name);
        }
        n = line_text(line, n, " capacity ");
        n = line_num(line, n, (unsigned long)block_service_capacity(i));
        line_text(line, n, " sectors\n");
        mk_console_puts(line);
    }
    if (count <= 0 || capacity == 0) {
        mk_console_puts("[block] no block device\n");
        mk_exit(1);
    }
    if (mk_service_register(OA_APP_ID, 1, OA_APP_ENDPOINT) != 0) {
        mk_console_puts("[block] service register failed\n");
    }

    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(OA_APP_ENDPOINT, &msg) < 0) {
            break;
        }
        msg.code = block_service_handle(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
