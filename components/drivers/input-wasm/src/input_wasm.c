/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly input driver.  All interaction comes from the browser canvas
 * through the oa_wasm_pointer_event export; events are stored in a small
 * shared linear-memory ring and consumed by the resident desktop process.
 */

#include "input_wasm.h"

#include <string.h>

#define INPUT_WASM_QUEUE 64u

static input_event_t g_queue[INPUT_WASM_QUEUE];
static unsigned int g_head;
static unsigned int g_tail;
static unsigned int g_mouse_ready;

int input_wasm_push(unsigned int type, unsigned int code, int value,
                    int x, int y, int wheel) {
    unsigned int next = (g_head + 1u) % INPUT_WASM_QUEUE;
    if (next == g_tail) {
        g_tail = (g_tail + 1u) % INPUT_WASM_QUEUE;
    }
    input_event_t *ev = &g_queue[g_head];
    memset(ev, 0, sizeof(*ev));
    ev->type = type;
    ev->code = code;
    ev->value = value;
    ev->x = x;
    ev->y = y;
    ev->wheel = wheel;
    g_head = next;
    g_mouse_ready = 1;
    return 0;
}

int input_wasm_pop(input_event_t *out) {
    if (!out || g_tail == g_head) {
        return 0;
    }
    *out = g_queue[g_tail];
    g_tail = (g_tail + 1u) % INPUT_WASM_QUEUE;
    return 1;
}

int input_wasm_pending(void) {
    return (int)((g_head + INPUT_WASM_QUEUE - g_tail) % INPUT_WASM_QUEUE);
}

int input_init(void) {
    return 0;
}

int input_poll(void) {
    return input_wasm_pending();
}

int input_read(input_event_t *out) {
    return input_wasm_pop(out);
}

int input_keyboard_ready(void) {
    return 0;
}

int input_mouse_ready(void) {
    return g_mouse_ready;
}

extern int posix_proc_resume_blocked(void);

/* Exported to JavaScript: kind is INPUT_WASM_POINTER_DOWN/UP/MOVE. */
int oa_wasm_pointer_event(int kind, int x, int y, int pressed) {
    input_wasm_push(OA_INPUT_EVENT_TOUCH, (unsigned int)kind, pressed, x, y, 0);
    (void)posix_proc_resume_blocked();
    return 3;
}
