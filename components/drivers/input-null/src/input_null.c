/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * input.v1 no-op driver for SC8280XP early bring-up.  xserver links the
 * usb_hid_* event API directly; this stub keeps the window server running
 * without touching the Pi DWC2 MMIO window while the real USB/PCIe HID path
 * is not yet implemented.
 */

#include "usb_hid.h"

int usb_hid_init(void) {
    return 0;
}

int usb_hid_poll(void) {
    return 0;
}

int usb_hid_read_event(oa_input_event_t *out) {
    (void)out;
    return 0;
}

int usb_hid_keyboard_ready(void) {
    return 0;
}

int usb_hid_mouse_ready(void) {
    return 0;
}
