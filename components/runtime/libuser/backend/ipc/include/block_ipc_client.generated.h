/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from block.ipc; do not edit.
 */

#include "oa_ipc.h"

#include "block_ipc_wire.generated.h"

long block_ipc_attach(unsigned long magic, unsigned long version, unsigned int device_id, unsigned int cap) {
    oa_ipc_msg_t msg;
    block_ipc_encode_attach(&msg, magic, version, device_id, cap);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[4];
}

long block_ipc_capacity(unsigned int device_id) {
    oa_ipc_msg_t msg;
    block_ipc_encode_capacity(&msg, device_id);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[1];
}

long block_ipc_read(unsigned int device_id, unsigned long lba, unsigned int count) {
    oa_ipc_msg_t msg;
    block_ipc_encode_read(&msg, lba, count, device_id);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long block_ipc_write(unsigned int device_id, unsigned long lba, unsigned int count) {
    oa_ipc_msg_t msg;
    block_ipc_encode_write(&msg, lba, count, device_id);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long block_ipc_flush(unsigned int device_id) {
    oa_ipc_msg_t msg;
    block_ipc_encode_flush(&msg, device_id);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
