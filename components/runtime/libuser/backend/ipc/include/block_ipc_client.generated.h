/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from block.ipc; do not edit.
 */

#include "mk.h"

#include "block_ipc_wire.generated.h"

long block_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    mk_msg_t msg;
    block_ipc_encode_attach(&msg, magic, version, cap);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[4];
}

long block_ipc_capacity(void) {
    mk_msg_t msg;
    block_ipc_encode_capacity(&msg);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[1];
}

long block_ipc_read(unsigned long lba, unsigned int count) {
    mk_msg_t msg;
    block_ipc_encode_read(&msg, lba, count);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long block_ipc_write(unsigned long lba, unsigned int count) {
    mk_msg_t msg;
    block_ipc_encode_write(&msg, lba, count);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long block_ipc_flush(void) {
    mk_msg_t msg;
    block_ipc_encode_flush(&msg);
    long rc = block_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
