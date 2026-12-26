/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP real-hardware USB/input service process.
 *
 * One EL0 system service process owns all three DWC3 xHCI controllers
 * (matching YiYiYa's initialization order hc2 -> hc0 -> hc1) and exposes on
 * its endpoint:
 *   - block.v1 IPC: card-reader FAT32 root disk (via services/block)
 *   - input IPC: poll/read keyboard, mouse/touchpad and touchscreen events
 */

#include "block_ipc.h"
#include "block_service.h"
#include "input.h"
#include "input_ipc.h"
#include "libuser.h"
#include "mk.h"
#include "oa_app_config.generated.h"
#include "touch_himax.h"
#include "usb_xhci_sc8280xp.h"

#define USB_INPUT_QUEUE 64u

static oa_input_event_t g_input_queue[USB_INPUT_QUEUE];
static unsigned int g_input_head;
static unsigned int g_input_tail;
static unsigned long g_input_dropped;
static int g_service_ep;
static mk_msg_t g_deferred_msgs[8];
static int g_deferred_n;

static void usb_hid_poll_due(void) {
    static unsigned long last_ms;
    unsigned long now = (unsigned long)oa_clock_ms();
    if (last_ms != 0 && now >= last_ms && now - last_ms < 4UL) {
        return;
    }
    last_ms = now ? now : 1;
    usb_xhci_hid_poll();
}

static void input_queue_push(const oa_input_event_t *ev, void *ctx) {
    (void)ctx;
    if (!ev) {
        return;
    }
    unsigned int next = (g_input_head + 1u) % USB_INPUT_QUEUE;
    if (next == g_input_tail) {
        g_input_tail = (g_input_tail + 1u) % USB_INPUT_QUEUE;
        g_input_dropped++;
    }
    g_input_queue[g_input_head] = *ev;
    g_input_head = next;
}

static unsigned int input_queue_count(void) {
    return (g_input_head + USB_INPUT_QUEUE - g_input_tail) %
           USB_INPUT_QUEUE;
}

static int input_queue_pop(oa_input_event_t *out) {
    if (!out || g_input_tail == g_input_head) {
        return 0;
    }
    *out = g_input_queue[g_input_tail];
    g_input_tail = (g_input_tail + 1u) % USB_INPUT_QUEUE;
    return 1;
}

static void handle_input_request(mk_msg_t *msg) {
    if (!msg) {
        return;
    }
    if (msg->label == OA_INPUT_IPC_OP_POLL) {
        usb_hid_poll_due();
        msg->words[OA_INPUT_IPC_WORD_KB_READY] =
            (unsigned long)usb_xhci_hid_keyboard_ready();
        msg->words[OA_INPUT_IPC_WORD_MOUSE_READY] =
            (unsigned long)usb_xhci_hid_mouse_ready();
        msg->words[OA_INPUT_IPC_WORD_PENDING] =
            (unsigned long)input_queue_count();
        msg->words[OA_INPUT_IPC_WORD_TOUCH_READY] =
            (unsigned long)touch_ready();
        msg->code = 0;
        return;
    }
    if (msg->label == OA_INPUT_IPC_OP_READ) {
        oa_input_event_t ev;
        if (input_queue_pop(&ev)) {
            msg->words[OA_INPUT_IPC_WORD_TYPE] = (unsigned long)ev.type;
            msg->words[OA_INPUT_IPC_WORD_CODE] = (unsigned long)ev.code;
            msg->words[OA_INPUT_IPC_WORD_VALUE] =
                (unsigned long)(long)ev.value;
            msg->words[OA_INPUT_IPC_WORD_X] = (unsigned long)(long)ev.x;
            msg->words[OA_INPUT_IPC_WORD_Y] = (unsigned long)(long)ev.y;
            msg->words[OA_INPUT_IPC_WORD_WHEEL] =
                (unsigned long)(long)ev.wheel;
            msg->code = 1;
        } else {
            msg->code = 0;
        }
        return;
    }
    msg->code = -22;
}

static void usb_service_yield(void) {
    if (g_service_ep <= 0) {
        return;
    }
    mk_msg_t msg;
    int burst = 0;
    while (burst < 8 && mk_ipc_try_recv(g_service_ep, &msg) == 0) {
        if (msg.label == OA_INPUT_IPC_OP_POLL ||
            msg.label == OA_INPUT_IPC_OP_READ) {
            handle_input_request(&msg);
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
        } else if (g_deferred_n < (int)(sizeof(g_deferred_msgs) /
                                       sizeof(g_deferred_msgs[0]))) {
            g_deferred_msgs[g_deferred_n++] = msg;
        } else {
            msg.label = MK_OP_REPLY;
            msg.code = -11;
            mk_ipc_reply(&msg);
        }
        burst++;
    }
}

static void usb_service_dispatch(mk_msg_t *msg) {
    if (msg->label == OA_INPUT_IPC_OP_POLL ||
        msg->label == OA_INPUT_IPC_OP_READ) {
        handle_input_request(msg);
    } else {
        msg->code = block_service_handle(msg);
    }
    msg->label = MK_OP_REPLY;
    mk_ipc_reply(msg);
}

int main(void) {
    if (block_service_init() != 0) {
        mk_console_puts("[usb] block init failed\n");
        for (;;) {
            mk_sleep_ticks(100);
        }
    }
    usb_xhci_hid_set_event_sink(input_queue_push, 0);
    touch_himax_set_event_sink(input_queue_push, 0);
    touch_himax_set_yield(usb_service_yield);
    int touch_rc = touch_init();
    int ep = OA_APP_ENDPOINT;
    if (ep <= 0) {
        ep = MK_EP_BLOCK;
    }
    g_service_ep = ep;
    (void)mk_service_register(OA_INPUT_IPC_SERVICE_NAME, 1, ep);
    {
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[usb] service online ep=%d sectors=%lu touch=%d\n",
                            ep, (unsigned long)block_service_capacity(),
                            touch_rc == 0 ? 1 : 0);
        if (n > 0) {
            (void)oa_write_sync(1, line, (unsigned long)n);
        }
    }
    usb_xhci_set_log_async(1);
    unsigned long last_diag_ms = 0;
    for (;;) {
        mk_msg_t msg;
        /* Block in IPC receive so xserver input polls are handled immediately
         * instead of waiting for a sleep(2) tick.  xserver polls at least
         * every 5 ms, which also drives usb_xhci_poll() housekeeping. */
        if (mk_ipc_recv(ep, &msg) < 0) {
            mk_sleep_ticks(1);
            continue;
        }
        int burst = 0;
        do {
            usb_service_dispatch(&msg);
            if (++burst >= 16) {
                break;
            }
        } while (mk_ipc_try_recv(ep, &msg) == 0);
        (void)touch_poll();
        if (!touch_ready()) {
            static unsigned long touch_retry_ms;
            unsigned long now_ms = (unsigned long)oa_clock_ms();
            if (touch_retry_ms == 0 ||
                (now_ms >= touch_retry_ms && now_ms - touch_retry_ms >= 500UL)) {
                touch_retry_ms = now_ms ? now_ms : 1;
                if (touch_init() == 0) {
                    mk_console_puts("[usb] touch retry ready\n");
                }
            }
        }
        for (int i = 0; i < g_deferred_n; i++) {
            mk_msg_t deferred = g_deferred_msgs[i];
            if (deferred.label == OA_INPUT_IPC_OP_POLL ||
                deferred.label == OA_INPUT_IPC_OP_READ) {
                handle_input_request(&deferred);
            } else {
                deferred.code = block_service_handle(&deferred);
            }
            deferred.label = MK_OP_REPLY;
            mk_ipc_reply(&deferred);
        }
        g_deferred_n = 0;
        usb_xhci_poll();
        unsigned long now_ms = (unsigned long)oa_clock_ms();
        if (last_diag_ms == 0) {
            last_diag_ms = now_ms ? now_ms : 1;
        } else if (now_ms >= last_diag_ms &&
                   now_ms - last_diag_ms >= 5000u) {
            last_diag_ms = now_ms;
            unsigned long hp = 0, mr = 0, me = 0, kr = 0, rst = 0;
            unsigned long tp = 0, tf = 0, te = 0;
            unsigned long edge = 0, rd = 0, fail = 0, fb = 0;
            unsigned long mep = 0, mfl = 0, mdeq = 0, mtrb = 0, mctx = 0;
            unsigned int ti = 0;
            usb_xhci_hid_get_stats(&hp, &mr, &me, &kr, &rst);
            touch_get_stats(&tp, &tf, &te, &ti);
            touch_get_debug_stats(&edge, &rd, &fail, &fb);
            usb_xhci_hid_mouse_debug(&mep, &mfl, &mdeq, &mtrb, &mctx);
            char diag[320];
            int dn = oa_snprintf(
                diag, sizeof(diag),
                "[usb] diag hp=%lu mr=%lu me=%lu kr=%lu rst=%lu q=%u "
                "drop=%lu tp=%lu tf=%lu te=%lu ti=%u edge=%lu rd=%lu "
                "fail=%lu fb=%lu mep=%02lx mfl=%lx "
                "mdeq=%08lx mtrb=%08lx mctx=%08lx\n",
                hp, mr, me, kr, rst, input_queue_count(), g_input_dropped,
                tp, tf, te, ti, edge, rd, fail, fb, mep, mfl, mdeq, mtrb,
                mctx);
            if (dn > 0) {
                (void)oa_write(1, diag, (unsigned long)dn);
            }
        }
    }
    return 0;
}
