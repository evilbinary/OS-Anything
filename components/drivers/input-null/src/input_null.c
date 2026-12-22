/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * input.v1 no-op provider for early bring-up/QEMU validation.  xserver links
 * this implementation directly; it never touches hardware and reports no
 * events, keeping the window server alive before a real input provider is
 * selected.
 */

#include "input.h"

int input_init(void) {
    return 0;
}

int input_poll(void) {
    return 0;
}

int input_read(input_event_t *out) {
    (void)out;
    return 0;
}

int input_keyboard_ready(void) {
    return 0;
}

int input_mouse_ready(void) {
    return 0;
}
