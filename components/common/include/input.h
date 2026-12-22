/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * input.v1 public event ABI and provider API consumed by xserver.
 * All input providers (input-null, usb-hid, input-usb-ipc) implement this
 * header; the profile selects exactly one input.v1 provider.
 */

#ifndef OA_INPUT_H
#define OA_INPUT_H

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
} input_event_t;
typedef input_event_t oa_input_event_t;

/* Driver-to-service callback used by input drivers that do not own the
 * process-wide event queue (for example USB HID and touchscreen drivers). */
typedef void (*oa_input_emit_fn)(const oa_input_event_t *ev, void *ctx);

int input_init(void);
int input_poll(void);
int input_read(input_event_t *out);
int input_keyboard_ready(void);
int input_mouse_ready(void);

#endif /* OA_INPUT_H */
