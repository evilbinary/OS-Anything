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

#ifndef OA_BLUETOOTH_IPC_WIRE_GENERATED_H
#define OA_BLUETOOTH_IPC_WIRE_GENERATED_H

static inline void bluetooth_ipc_put_string(oa_ipc_msg_t *msg, unsigned int word,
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

static inline int bluetooth_ipc_get_string(const oa_ipc_msg_t *msg,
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

static inline void bluetooth_ipc_put_bytes(oa_ipc_msg_t *msg, unsigned int word,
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

static inline unsigned long bluetooth_ipc_get_bytes(const oa_ipc_msg_t *msg,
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

static inline void bluetooth_ipc_encode_attach(oa_ipc_msg_t *msg, unsigned long magic, unsigned long version, unsigned int cap) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_ATTACH;
    msg->words[0] = (unsigned long)(magic);
    msg->words[1] = (unsigned long)(version);
    msg->cap = (unsigned int)(cap);
}

static inline void bluetooth_ipc_encode_init(oa_ipc_msg_t *msg) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_INIT;
}

static inline void bluetooth_ipc_encode_get_status(oa_ipc_msg_t *msg) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_GET_STATUS;
}

static inline void bluetooth_ipc_encode_command(oa_ipc_msg_t *msg, unsigned int opcode, unsigned int length, unsigned int cap) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_COMMAND;
    msg->words[0] = (unsigned long)(opcode);
    msg->words[1] = (unsigned long)(length);
    msg->words[2] = (unsigned long)(cap);
}

static inline void bluetooth_ipc_encode_read_event(oa_ipc_msg_t *msg, unsigned int cap) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_READ_EVENT;
    msg->words[0] = (unsigned long)(cap);
}

static inline void bluetooth_ipc_encode_reset(oa_ipc_msg_t *msg, unsigned int enable) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = BT_IPC_OP_RESET;
    msg->words[0] = (unsigned long)(enable);
}

#endif /* OA_BLUETOOTH_IPC_WIRE_GENERATED_H */
