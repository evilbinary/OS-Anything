/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from display.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "display_ipc.h"

#include "display_ipc_wire.generated.h"

long display_ipc_open(const char *name) {
    oa_ipc_msg_t msg;
    display_ipc_encode_open(&msg, name);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long display_ipc_close(int dev) {
    oa_ipc_msg_t msg;
    display_ipc_encode_close(&msg, dev);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_info_status(int dev) {
    oa_ipc_msg_t msg;
    display_ipc_encode_info(&msg, dev);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_set_mode(int dev, unsigned int width, unsigned int height, unsigned int bpp) {
    oa_ipc_msg_t msg;
    display_ipc_encode_set_mode(&msg, dev, width, height, bpp);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_fill(int dev, unsigned int rgb888) {
    oa_ipc_msg_t msg;
    display_ipc_encode_fill(&msg, dev, rgb888);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_flush(int dev) {
    oa_ipc_msg_t msg;
    display_ipc_encode_flush(&msg, dev);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_fill_rect(int dev, unsigned int x, unsigned int y, unsigned int width, unsigned int height, unsigned int rgb888) {
    oa_ipc_msg_t msg;
    display_ipc_encode_fill_rect(&msg, dev, x, y, width, height, rgb888);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long display_ipc_flush_rect(int dev, unsigned int x, unsigned int y, unsigned int width, unsigned int height) {
    oa_ipc_msg_t msg;
    display_ipc_encode_flush_rect(&msg, dev, x, y, width, height);
    long rc = display_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
