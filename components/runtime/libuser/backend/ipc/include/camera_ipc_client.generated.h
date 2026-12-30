/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from camera.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "camera_ipc.h"

#include "camera_ipc_wire.generated.h"

long camera_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_attach(&msg, magic, version, cap);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long camera_ipc_init(void) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_init(&msg);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long camera_ipc_get_status(void) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_get_status(&msg);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long camera_ipc_set_streaming(unsigned int enable) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_set_streaming(&msg, enable);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long camera_ipc_capture_raw10(unsigned int cap) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_capture_raw10(&msg, cap);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long camera_ipc_set_param(unsigned int param, unsigned int value) {
    oa_ipc_msg_t msg;
    camera_ipc_encode_set_param(&msg, param, value);
    long rc = camera_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}
