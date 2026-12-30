/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Headless libgui event stubs for the SDL yiyiya backend.
 */

#include "event.h"

#include <string.h>

int event_init(void) {
    return 0;
}

int event_poll(event_t *event) {
    if (event) {
        memset(event, 0, sizeof(*event));
    }
    return 0;
}

int event_read_mouse(mouse_data_t *mouse_data) {
    (void)mouse_data;
    return 0;
}

int event_read_key(u32 *key) {
    (void)key;
    return 0;
}

int event_read_joystick(u32 *key) {
    (void)key;
    return 0;
}
