/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from bluetooth.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "bluetooth_ipc.h"

#include "bluetooth_ipc_wire.generated.h"

long bluetooth_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_attach(&msg, magic, version, cap);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long bluetooth_ipc_init(void) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_init(&msg);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long bluetooth_ipc_get_status(void) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_get_status(&msg);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long bluetooth_ipc_command(unsigned int opcode, unsigned int length, unsigned int cap) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_command(&msg, opcode, length, cap);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long bluetooth_ipc_read_event(unsigned int cap) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_read_event(&msg, cap);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long bluetooth_ipc_reset(unsigned int enable) {
    oa_ipc_msg_t msg;
    bluetooth_ipc_encode_reset(&msg, enable);
    long rc = bluetooth_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}
