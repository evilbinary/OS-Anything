/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from power.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "power_ipc.h"

#include "power_ipc_wire.generated.h"

long power_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    power_ipc_encode_attach(&msg, magic, version, cap);
    long rc = power_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long power_ipc_init(void) {
    oa_ipc_msg_t msg;
    power_ipc_encode_init(&msg);
    long rc = power_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long power_ipc_poll(void) {
    oa_ipc_msg_t msg;
    power_ipc_encode_poll(&msg);
    long rc = power_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long power_ipc_get_status(void) {
    oa_ipc_msg_t msg;
    power_ipc_encode_get_status(&msg);
    long rc = power_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
