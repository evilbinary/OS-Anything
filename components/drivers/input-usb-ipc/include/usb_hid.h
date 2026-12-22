/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Input event API consumed by xserver and produced by the SC8280XP USB/touch
 * input service over IPC.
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
