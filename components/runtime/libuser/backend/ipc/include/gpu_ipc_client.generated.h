/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpu.ipc; do not edit.
 */

#include "mk.h"
#include "gpu_ipc.h"

#include "gpu_ipc_wire.generated.h"

long gpu_ipc_open(const char *name) {
    mk_msg_t msg;
    gpu_ipc_encode_open(&msg, name);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_ipc_close(int dev) {
    mk_msg_t msg;
    gpu_ipc_encode_close(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_info_status(int dev) {
    mk_msg_t msg;
    gpu_ipc_encode_info(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
