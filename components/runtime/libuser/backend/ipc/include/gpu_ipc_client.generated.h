/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpu.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "gpu_ipc.h"

#include "gpu_ipc_wire.generated.h"

long gpu_ipc_open(const char *name) {
    oa_ipc_msg_t msg;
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
    oa_ipc_msg_t msg;
    gpu_ipc_encode_close(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_info_status(int dev) {
    oa_ipc_msg_t msg;
    gpu_ipc_encode_info(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_comp_caps_status(int dev) {
    oa_ipc_msg_t msg;
    gpu_ipc_encode_comp_caps(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_comp_fill(int dev, unsigned long long phys, unsigned long long geom, unsigned long long stride_fmt, unsigned long long rect, unsigned int color) {
    oa_ipc_msg_t msg;
    gpu_ipc_encode_comp_fill(&msg, dev, phys, geom, stride_fmt, rect, color);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_comp_blit(int dev, unsigned long long src_phys, unsigned long long src_geom, unsigned long long src_sf, unsigned long long src_rect, unsigned long long dst_phys, unsigned long long dst_geom, unsigned long long dst_sf, unsigned long long dst_rect, unsigned int flags) {
    oa_ipc_msg_t msg;
    gpu_ipc_encode_comp_blit(&msg, dev, src_phys, src_geom, src_sf, src_rect, dst_phys, dst_geom, dst_sf, dst_rect, flags);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_ipc_comp_sync(int dev) {
    oa_ipc_msg_t msg;
    gpu_ipc_encode_comp_sync(&msg, dev);
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
