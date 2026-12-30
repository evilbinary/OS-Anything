/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpio.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "gpio_ipc.h"

#include "gpio_ipc_wire.generated.h"

long gpio_ipc_config(unsigned int gpio, unsigned int pin, unsigned int val) {
    oa_ipc_msg_t msg;
    gpio_ipc_encode_config(&msg, gpio, pin, val);
    long rc = gpio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpio_ipc_pull(unsigned int gpio, unsigned int pin, unsigned int val) {
    oa_ipc_msg_t msg;
    gpio_ipc_encode_pull(&msg, gpio, pin, val);
    long rc = gpio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpio_ipc_output(unsigned int gpio, unsigned int pin, unsigned int val) {
    oa_ipc_msg_t msg;
    gpio_ipc_encode_output(&msg, gpio, pin, val);
    long rc = gpio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpio_ipc_input(unsigned int gpio, unsigned int pin) {
    oa_ipc_msg_t msg;
    gpio_ipc_encode_input(&msg, gpio, pin);
    long rc = gpio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}
