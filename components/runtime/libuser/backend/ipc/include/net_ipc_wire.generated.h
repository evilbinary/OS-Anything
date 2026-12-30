/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from net.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "net_ipc.h"

#ifndef OA_NET_IPC_WIRE_GENERATED_H
#define OA_NET_IPC_WIRE_GENERATED_H

static inline void net_ipc_put_string(oa_ipc_msg_t *msg, unsigned int word,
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

static inline int net_ipc_get_string(const oa_ipc_msg_t *msg,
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

static inline void net_ipc_put_bytes(oa_ipc_msg_t *msg, unsigned int word,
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

static inline unsigned long net_ipc_get_bytes(const oa_ipc_msg_t *msg,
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

static inline void net_ipc_encode_open(oa_ipc_msg_t *msg, const char *name) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_OPEN;
    net_ipc_put_string(msg, 0, name, 16UL);
}

static inline int net_ipc_decode_open_name(const oa_ipc_msg_t *msg, char *out, unsigned long max) {
    return net_ipc_get_string(msg, 0, out, max);
}

static inline void net_ipc_encode_close(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_CLOSE;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void net_ipc_encode_attach(oa_ipc_msg_t *msg, unsigned long magic, unsigned long version, unsigned int cap) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_ATTACH;
    msg->words[0] = (unsigned long)(magic);
    msg->words[1] = (unsigned long)(version);
    msg->cap = (unsigned int)(cap);
}

static inline void net_ipc_encode_mac(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_MAC;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void net_ipc_encode_link(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_LINK;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void net_ipc_encode_info(oa_ipc_msg_t *msg, int dev, unsigned long count) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_INFO;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(count);
}

static inline void net_ipc_encode_stats(oa_ipc_msg_t *msg, int dev, unsigned long count) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_STATS;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(count);
}

static inline void net_ipc_encode_read(oa_ipc_msg_t *msg, int dev, unsigned long len) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_READ;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(len);
}

static inline void net_ipc_encode_write(oa_ipc_msg_t *msg, int dev, unsigned long len) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = NET_IPC_OP_WRITE;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(len);
}

#endif /* OA_NET_IPC_WIRE_GENERATED_H */
