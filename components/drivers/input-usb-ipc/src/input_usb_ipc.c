/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * IPC client for the SC8280XP USB/touch input service.  The service owns
 * xHCI/HID and the Himax touchscreen; xserver only sees this input.v1 API.
 */

#include "usb_hid.h"

#include "mk.h"

#define USB_INPUT_ENDPOINT 8
#define USB_INPUT_OP_POLL 0x100UL
#define USB_INPUT_OP_READ 0x101UL

static int g_bound;
static int g_kb_ready;
static int g_mouse_ready;
static unsigned long g_pending;

static int ensure_bound(void) {
    if (g_bound) {
        return 0;
    }
    long token = mk_cap_token(MK_CAP_OBJ_ENDPOINT, USB_INPUT_ENDPOINT);
    if (token <= 0) {
        return -2;
    }
    mk_ipc_bind_cap(USB_INPUT_ENDPOINT, (unsigned int)token);
    g_bound = 1;
    return 0;
}

static long input_call(mk_msg_t *msg) {
    if (ensure_bound() != 0) {
        return -2;
    }
    long rc = -11;
    for (int i = 0; i < 4000; i++) {
        rc = mk_ipc_call(USB_INPUT_ENDPOINT, msg);
        if (rc != -11 && rc != -32) {
            return rc;
        }
        mk_sleep_ticks(2);
    }
    return rc;
}

int usb_hid_init(void) {
    return ensure_bound();
}

int usb_hid_poll(void) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = USB_INPUT_OP_POLL;
    long rc = input_call(&msg);
    if (rc < 0 || msg.code < 0) {
        return 0;
    }
    g_kb_ready = (int)msg.words[0];
    g_mouse_ready = (int)msg.words[1];
    g_pending = msg.words[2];
    return (int)g_pending;
}

int usb_hid_read_event(oa_input_event_t *out) {
    if (!out || g_pending == 0) {
        return 0;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = USB_INPUT_OP_READ;
    long rc = input_call(&msg);
    if (rc < 0 || msg.code <= 0) {
        g_pending = 0;
        return 0;
    }
    out->type = (unsigned int)msg.words[0];
    out->code = (unsigned int)msg.words[1];
    out->value = (int)(long)msg.words[2];
    out->x = (int)(long)msg.words[3];
    out->y = (int)(long)msg.words[4];
    out->wheel = (int)(long)msg.words[5];
    if (g_pending > 0) {
        g_pending--;
    }
    return 1;
}

int usb_hid_keyboard_ready(void) {
    return g_kb_ready;
}

int usb_hid_mouse_ready(void) {
    return g_mouse_ready;
}
