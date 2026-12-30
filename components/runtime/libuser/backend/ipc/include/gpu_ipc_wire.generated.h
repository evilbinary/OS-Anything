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

#ifndef OA_GPU_IPC_WIRE_GENERATED_H
#define OA_GPU_IPC_WIRE_GENERATED_H

static inline void gpu_ipc_put_string(oa_ipc_msg_t *msg, unsigned int word,
                                      const char *text, unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    if (max < cap) {
        cap = max;
    }
    unsigned long i = 0;
    if (text) {
        while (text[i] && i + 1 < cap) {
            dst[i] = (unsigned char)text[i];
            i++;
        }
    }
    dst[i] = 0;
}

static inline int gpu_ipc_get_string(const oa_ipc_msg_t *msg,
                                     unsigned int word, char *out,
                                     unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned long i = 0;
    if (!out || max == 0) {
        return -1;
    }
    while (i + 1 < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
    return (int)i;
}

static inline void gpu_ipc_put_bytes(oa_ipc_msg_t *msg, unsigned int word,
                                     const void *data, unsigned long len,
                                     unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    const unsigned char *src = (const unsigned char *)data;
    if (!src) {
        return;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
}

static inline unsigned long gpu_ipc_get_bytes(const oa_ipc_msg_t *msg,
                                              unsigned int word, void *out,
                                              unsigned long len, unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned char *dst = (unsigned char *)out;
    if (!dst) {
        return 0;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    return len;
}

static inline void gpu_ipc_encode_open(oa_ipc_msg_t *msg, const char *name) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_OPEN;
    gpu_ipc_put_string(msg, 0, name, 16UL);
}

static inline int gpu_ipc_decode_open_name(const oa_ipc_msg_t *msg, char *out, unsigned long max) {
    return gpu_ipc_get_string(msg, 0, out, max);
}

static inline void gpu_ipc_encode_close(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_CLOSE;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void gpu_ipc_encode_info(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_INFO;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void gpu_ipc_encode_comp_caps(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_COMP_CAPS;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void gpu_ipc_encode_comp_fill(oa_ipc_msg_t *msg, int dev, unsigned long long phys, unsigned long long geom, unsigned long long stride_fmt, unsigned long long rect, unsigned int color) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_COMP_FILL;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(phys);
    msg->words[2] = (unsigned long)(geom);
    msg->words[3] = (unsigned long)(stride_fmt);
    msg->words[4] = (unsigned long)(rect);
    msg->words[5] = (unsigned long)(color);
}

static inline void gpu_ipc_encode_comp_blit(oa_ipc_msg_t *msg, int dev, unsigned long long src_phys, unsigned long long src_geom, unsigned long long src_sf, unsigned long long src_rect, unsigned long long dst_phys, unsigned long long dst_geom, unsigned long long dst_sf, unsigned long long dst_rect, unsigned int flags) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_COMP_BLIT;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(src_phys);
    msg->words[2] = (unsigned long)(src_geom);
    msg->words[3] = (unsigned long)(src_sf);
    msg->words[4] = (unsigned long)(src_rect);
    msg->words[5] = (unsigned long)(dst_phys);
    msg->words[6] = (unsigned long)(dst_geom);
    msg->words[7] = (unsigned long)(dst_sf);
    msg->words[8] = (unsigned long)(dst_rect);
    msg->words[9] = (unsigned long)(flags);
}

static inline void gpu_ipc_encode_comp_sync(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_IPC_OP_COMP_SYNC;
    msg->words[0] = (unsigned long)(long)(dev);
}

#endif /* OA_GPU_IPC_WIRE_GENERATED_H */
