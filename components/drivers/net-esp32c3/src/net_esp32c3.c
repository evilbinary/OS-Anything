/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch networking skeleton.  The real WiFi driver will be ported
 * against ESP-IDF next; the UI and board already talk to this stable API.
 */

#include "net_esp32c3.h"

#include "serial.h"
#include "string.h"

static net_esp32c3_status_t s_status;
static volatile int s_scan_pending;

int net_esp32c3_init(void) {
    memset(&s_status, 0, sizeof(s_status));
    s_status.scan_mode = 1;
    s_status.scanning = 0;
    s_status.scan_count = 0;
    s_scan_pending = 0;
    serial_puts("[watch] wifi init mode=scan\n");
    return 0;
}

void net_esp32c3_request_scan(void) {
    s_scan_pending = 1;
}

void net_esp32c3_poll(void) {
    if (s_scan_pending) {
        s_scan_pending = 0;
        s_status.scanning = 0;
        s_status.scan_count = 0;
        serial_puts("[watch] wifi scan requested\n");
    }
}

void net_esp32c3_snapshot(net_esp32c3_status_t *out) {
    if (!out) {
        return;
    }
    *out = s_status;
}
