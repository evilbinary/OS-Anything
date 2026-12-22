/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP real-hardware USB service process.
 *
 * One EL0 process owns all three DWC3 xHCI controllers (matching YiYiYa's
 * initialization order hc2 -> hc0 -> hc1) and exposes:
 *   - block.v1 IPC on its service endpoint (card-reader FAT32 root disk)
 *   - a small poll/read input IPC endpoint for HID keyboard/touchpad events
 */

#include "block_ipc.h"
#include "block_service.h"
#include "libuser.h"
#include "mk.h"
#include "oa_app_config.generated.h"
#include "sc_usb.h"
#include "touch_himax.h"

#define USB_INPUT_OP_POLL 0x100UL
#define USB_INPUT_OP_READ 0x101UL

static int g_input_generation;

static void handle_input_request(mk_msg_t *msg) {
    if (!msg) {
        return;
    }
    if (msg->label == USB_INPUT_OP_POLL) {
        sc_usb_hid_poll();
        touch_himax_poll();
        msg->words[0] = (unsigned long)sc_usb_hid_keyboard_ready();
        msg->words[1] = (unsigned long)sc_usb_hid_mouse_ready();
        msg->words[2] = (unsigned long)sc_usb_hid_pending();
        msg->words[3] = (unsigned long)touch_himax_ready();
        msg->code = 0;
        return;
    }
    if (msg->label == USB_INPUT_OP_READ) {
        sc_usb_input_event_t ev;
        if (sc_usb_hid_read_event(&ev)) {
            msg->words[0] = ev.type;
            msg->words[1] = ev.code;
            msg->words[2] = (unsigned long)(long)ev.value;
            msg->words[3] = (unsigned long)(long)ev.x;
            msg->words[4] = (unsigned long)(long)ev.y;
            msg->words[5] = (unsigned long)(long)ev.wheel;
            msg->code = 1;
        } else {
            msg->code = 0;
        }
        return;
    }
    msg->code = -22;
}

int main(void) {
    if (block_service_init() != 0) {
        mk_console_puts("[usb] block init failed\n");
        for (;;) {
            mk_sleep_ticks(100);
        }
    }
    int touch_rc = touch_himax_init();
    int ep = OA_APP_ENDPOINT;
    if (ep <= 0) {
        ep = MK_EP_BLOCK;
    }
    (void)mk_service_register(OA_APP_NAME, 1, ep);
    {
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[usb] service online ep=%d sectors=%lu touch=%d\n",
                            ep, (unsigned long)block_service_capacity(),
                            touch_rc == 0 ? 1 : 0);
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
    }
    for (;;) {
        mk_msg_t msg;
        while (mk_ipc_try_recv(ep, &msg) == 0) {
            if (msg.label >= USB_INPUT_OP_POLL) {
                handle_input_request(&msg);
            } else {
                msg.code = block_service_handle(&msg);
            }
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
        }
        sc_usb_poll();
        g_input_generation++;
        mk_sleep_ticks(2);
    }
    return 0;
}
