/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from fan.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "fan_ipc.h"

#include "fan_ipc_wire.generated.h"

long fan_ipc_open(const char *name) {
    oa_ipc_msg_t msg;
    fan_ipc_encode_open(&msg, name);
    long rc = fan_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fan_ipc_close(int dev) {
    oa_ipc_msg_t msg;
    fan_ipc_encode_close(&msg, dev);
    long rc = fan_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fan_ipc_set_level(int dev, unsigned int level) {
    oa_ipc_msg_t msg;
    fan_ipc_encode_set_level(&msg, dev, level);
    long rc = fan_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fan_ipc_get_level(int dev) {
    oa_ipc_msg_t msg;
    fan_ipc_encode_get_level(&msg, dev);
    long rc = fan_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fan_ipc_get_temp(int dev) {
    oa_ipc_msg_t msg;
    fan_ipc_encode_get_temp(&msg, dev);
    long rc = fan_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}
