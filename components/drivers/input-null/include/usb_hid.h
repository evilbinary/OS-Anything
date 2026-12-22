/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Public input event API shared with the EL0 USB HID driver and the
 * no-op input-null stub used before USB input is brought up.
 */

#ifndef OA_USB_HID_H
#define OA_USB_HID_H

#define OA_INPUT_EVENT_KEY 1U
#define OA_INPUT_EVENT_MOUSE 2U
#define OA_INPUT_EVENT_TOUCH 3U

typedef struct oa_input_event {
    unsigned int type;
    unsigned int code;
    int value;
    int x;
    int y;
    int wheel;
} oa_input_event_t;

int usb_hid_init(void);
int usb_hid_poll(void);
int usb_hid_read_event(oa_input_event_t *out);
int usb_hid_keyboard_ready(void);
int usb_hid_mouse_ready(void);

#endif /* OA_USB_HID_H */
