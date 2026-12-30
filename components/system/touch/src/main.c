/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Standalone touch service.  It owns the SPI6 / TLMM / Himax polling loop and
 * pushes decoded events to the input queue with one-way IPC, so a stalled
 * touch transfer can never starve USB storage or input service IPC.
 */

#include "input.h"
#include "input_ipc.h"
#include "runtime.h"
#include "touch_himax.h"

#define TOUCH_RETRY_MS 500UL

static void touch_push_event(const oa_input_event_t *ev, void *ctx) {
    (void)ctx;
    if (!ev) {
        return;
    }
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_INPUT_IPC_OP_PUSH;
    msg.words[OA_INPUT_IPC_WORD_TYPE] = (unsigned long)ev->type;
    msg.words[OA_INPUT_IPC_WORD_CODE] = (unsigned long)ev->code;
    msg.words[OA_INPUT_IPC_WORD_VALUE] = (unsigned long)(long)ev->value;
    msg.words[OA_INPUT_IPC_WORD_X] = (unsigned long)(long)ev->x;
    msg.words[OA_INPUT_IPC_WORD_Y] = (unsigned long)(long)ev->y;
    msg.words[OA_INPUT_IPC_WORD_WHEEL] = (unsigned long)(long)ev->wheel;
    (void)rt_ipc_send(OA_INPUT_IPC_DEFAULT_ENDPOINT, &msg);
}

int main(void) {
    touch_himax_set_event_sink(touch_push_event, 0);
    long next_init_ms = 0;
    for (;;) {
        if (!touch_ready()) {
            long now = rt_monotonic_ms();
            if (next_init_ms == 0 || now <= 0 || now >= next_init_ms) {
                (void)touch_init();
                next_init_ms = now > 0 ? now + (long)TOUCH_RETRY_MS : 0;
            }
            rt_sleep_ticks(20);
            continue;
        }
        (void)touch_poll();
        rt_sleep_ticks(1);
    }
    return 0;
}
