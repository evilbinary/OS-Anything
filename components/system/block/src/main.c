/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service process.  The protocol and device logic live in
 * services/block-service; this file only owns MK_EP_BLOCK, logging and the
 * request loop.
 */

#include "block_service.h"
#include "mk.h"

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

int main(void) {
    mk_console_puts("[block] microkernel block service online\n");
    if (block_service_init() != 0) {
        mk_console_puts("[block] virtio-blk init failed\n");
        mk_exit(1);
    }
    unsigned long long capacity = block_service_capacity();
    char line[64];
    unsigned long n = line_text(line, 0, "[block] capacity ");
    n = line_num(line, n, (unsigned long)capacity);
    line_text(line, n, " sectors\n");
    mk_console_puts(line);
    if (capacity == 0) {
        mk_console_puts("[block] no block device\n");
        mk_exit(1);
    }
    if (mk_service_register("block", 1, MK_EP_BLOCK) != 0) {
        mk_console_puts("[block] service register failed\n");
    }

    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_BLOCK, &msg) < 0) {
            break;
        }
        msg.code = block_service_handle(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
