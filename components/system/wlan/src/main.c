/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 WLAN service.  Links the SC8280XP WCN6855 driver directly, owns the
 * WLAN control endpoint and drives wlan_poll() in short sleep slices so the
 * controller state machine never busy-waits.
 */

#include "wlan.h"
#include "wlan_ipc.h"
#include "libuser.h"
#include "mk.h"
#include "oa_app_config.generated.h"

#include <stddef.h>

static void service_log(const char *text) {
    if (text) {
        (void)mk_console_write_async(text, mk_strlen(text));
    }
}

static void handle_request(mk_msg_t *msg) {
    msg->code = 0;
    switch (msg->label) {
    case WLAN_IPC_OP_STATUS: {
        wlan_status_t st;
        if (wlan_get_status(&st) != 0) {
            msg->code = WLAN_IPC_INVALID;
            return;
        }
        msg->words[0] = (unsigned long)st.scanning;
        msg->words[1] = (unsigned long)st.connected;
        msg->words[2] = (unsigned long)st.scan_count;
        msg->words[3] = (unsigned long)st.enabled;
        msg->words[4] = (unsigned long)st.auto_scan;
        msg->words[5] = (unsigned long)st.scan_seq;
        msg->words[6] = (unsigned long)(long)st.selected_ap;
        msg->words[7] = (unsigned long)st.have_ip;
        return;
    }
    case WLAN_IPC_OP_SCAN:
        msg->code = wlan_scan_request();
        return;
    case WLAN_IPC_OP_DISCONNECT:
        msg->code = wlan_disconnect();
        return;
    case WLAN_IPC_OP_AP: {
        int index = (int)msg->words[0];
        wlan_ap_t ap;
        if (wlan_get_scan_result(index, &ap) != 0) {
            msg->code = WLAN_IPC_INVALID;
            return;
        }
        size_t len = 0;
        while (len < WLAN_SSID_MAX && ap.ssid[len]) {
            len++;
        }
        msg->words[1] = (unsigned long)(long)ap.rssi;
        msg->words[2] = (unsigned long)len;
        unsigned char *dst = (unsigned char *)&msg->words[3];
        for (size_t i = 0; i < len; i++) {
            dst[i] = (unsigned char)ap.ssid[i];
        }
        if (len < 40) {
            dst[len] = 0;
        }
        return;
    }
    default:
        msg->code = WLAN_IPC_INVALID;
        return;
    }
}

int main(void) {
    if (wlan_init() != 0) {
        service_log("[wlan] init failed\n");
        for (;;) {
            mk_sleep_ticks(1000);
        }
    }
    int ep = OA_APP_ENDPOINT;
    if (ep <= 0) {
        ep = MK_EP_WLAN;
    }
    (void)mk_service_register(WLAN_IPC_SERVICE_NAME, 1, ep);
    {
        char line[96];
        int n = oa_snprintf(line, sizeof(line), "[wlan] service online ep=%d\n",
                            ep);
        if (n > 0) {
            (void)mk_console_write_async(line, (unsigned long)n);
        }
    }
    for (;;) {
        mk_msg_t msg;
        while (mk_ipc_try_recv(ep, &msg) == 0) {
            handle_request(&msg);
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
        }
        wlan_poll();
        mk_sleep_ticks(2);
    }
    return 0;
}
