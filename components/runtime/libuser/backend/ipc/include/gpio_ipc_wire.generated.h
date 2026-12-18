/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpio.ipc; do not edit.
 */

#include "mk.h"
#include "gpio_ipc.h"

#ifndef OA_GPIO_IPC_WIRE_GENERATED_H
#define OA_GPIO_IPC_WIRE_GENERATED_H

static inline void gpio_ipc_put_string(mk_msg_t *msg, unsigned int word,
                                       const char *text, unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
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

static inline int gpio_ipc_get_string(const mk_msg_t *msg,
                                      unsigned int word, char *out,
                                      unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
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

static inline void gpio_ipc_put_bytes(mk_msg_t *msg, unsigned int word,
                                      const void *data, unsigned long len,
                                      unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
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

static inline unsigned long gpio_ipc_get_bytes(const mk_msg_t *msg,
                                               unsigned int word, void *out,
                                               unsigned long len, unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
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

static inline void gpio_ipc_encode_config(mk_msg_t *msg, unsigned int gpio, unsigned int pin, unsigned int val) {
    memset(msg, 0, sizeof(*msg));
    msg->label = GPIO_IPC_OP_CONFIG;
    msg->words[0] = (unsigned long)(gpio);
    msg->words[1] = (unsigned long)(pin);
    msg->words[2] = (unsigned long)(val);
}

static inline void gpio_ipc_encode_pull(mk_msg_t *msg, unsigned int gpio, unsigned int pin, unsigned int val) {
    memset(msg, 0, sizeof(*msg));
    msg->label = GPIO_IPC_OP_PULL;
    msg->words[0] = (unsigned long)(gpio);
    msg->words[1] = (unsigned long)(pin);
    msg->words[2] = (unsigned long)(val);
}

static inline void gpio_ipc_encode_output(mk_msg_t *msg, unsigned int gpio, unsigned int pin, unsigned int val) {
    memset(msg, 0, sizeof(*msg));
    msg->label = GPIO_IPC_OP_OUTPUT;
    msg->words[0] = (unsigned long)(gpio);
    msg->words[1] = (unsigned long)(pin);
    msg->words[2] = (unsigned long)(val);
}

static inline void gpio_ipc_encode_input(mk_msg_t *msg, unsigned int gpio, unsigned int pin) {
    memset(msg, 0, sizeof(*msg));
    msg->label = GPIO_IPC_OP_INPUT;
    msg->words[0] = (unsigned long)(gpio);
    msg->words[1] = (unsigned long)(pin);
}

#endif /* OA_GPIO_IPC_WIRE_GENERATED_H */
