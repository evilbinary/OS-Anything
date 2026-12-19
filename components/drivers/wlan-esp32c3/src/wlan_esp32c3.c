/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 WLAN driver implementing the generic wlan.v1 ABI.  The real WiFi
 * hardware backend will be ported against ESP-IDF next; this skeleton owns
 * the auto-scan state machine, settings state and AP snapshot for the UI.
 */

#include "wlan.h"

#include "serial.h"
#include "string.h"
#include "timer.h"

#define WLAN_SCAN_INTERVAL_MS 10000U
#define WLAN_SCAN_DEMO_APS 3

static const wlan_ap_t s_demo_aps[WLAN_SCAN_DEMO_APS] = {
    {"OS-Anything", -42},
    {"Watch-Guest", -67},
    {"Home-2.4G", -81},
};

static wlan_status_t s_status;
static volatile int s_scan_pending;
static volatile int s_scan_manual;
static unsigned long long s_last_scan_tick;
static unsigned long long s_scan_done_tick;
static int s_auto_scan_logged;

static unsigned int wlan_hz(void) {
    unsigned int hz = timer_freq();
    return hz ? hz : 100U;
}

static void start_scan(int manual) {
    unsigned long long now = timer_ticks();
    unsigned int hz = wlan_hz();
    s_status.scanning = 1;
    s_last_scan_tick = now;
    s_scan_done_tick = now + (hz / 2U);
    if (manual) {
        serial_puts("[wlan] scan requested\n");
    } else if (!s_auto_scan_logged) {
        s_auto_scan_logged = 1;
        serial_puts("[wlan] auto scan\n");
    }
}

static void finish_scan(void) {
    int count = WLAN_SCAN_DEMO_APS;
    if (count > WLAN_MAX_APS) {
        count = WLAN_MAX_APS;
    }
    memset(s_status.aps, 0, sizeof(s_status.aps));
    for (int i = 0; i < count; i++) {
        strncpy(s_status.aps[i].ssid, s_demo_aps[i].ssid, WLAN_SSID_MAX);
        s_status.aps[i].ssid[WLAN_SSID_MAX] = '\0';
        s_status.aps[i].rssi = s_demo_aps[i].rssi;
    }
    s_status.scanning = 0;
    s_status.scan_count = count;
    s_status.scan_seq++;
    if (s_status.selected_ap >= count) {
        s_status.selected_ap = -1;
        s_status.selected_ssid[0] = '\0';
    }
}

int wlan_init(void) {
    memset(&s_status, 0, sizeof(s_status));
    s_status.enabled = 1;
    s_status.auto_scan = 1;
    s_status.selected_ap = -1;
    s_scan_pending = 0;
    s_scan_manual = 0;
    s_last_scan_tick = 0;
    s_scan_done_tick = 0;
    s_auto_scan_logged = 0;
    serial_puts("[wlan] esp32c3 init\n");
    return 0;
}

void wlan_poll(void) {
    unsigned long long now = timer_ticks();
    if (!s_status.enabled) {
        s_status.scanning = 0;
        s_scan_pending = 0;
        return;
    }
    if (s_status.scanning) {
        if (now >= s_scan_done_tick) {
            finish_scan();
        }
        return;
    }
    if (s_scan_pending) {
        int manual = s_scan_manual;
        s_scan_pending = 0;
        s_scan_manual = 0;
        start_scan(manual);
        return;
    }
    if (!s_status.auto_scan) {
        return;
    }
    unsigned long long interval =
        (unsigned long long)wlan_hz() * WLAN_SCAN_INTERVAL_MS / 1000ULL;
    if (s_last_scan_tick == 0 || now - s_last_scan_tick >= interval) {
        start_scan(0);
    }
}

int wlan_scan_request(void) {
    if (!s_status.enabled) {
        return -22;
    }
    s_scan_manual = 1;
    s_scan_pending = 1;
    return 0;
}

int wlan_get_status(wlan_status_t *out) {
    if (!out) {
        return -22;
    }
    *out = s_status;
    return 0;
}

int wlan_get_scan_result(int index, wlan_ap_t *out) {
    if (!out || index < 0 || index >= s_status.scan_count ||
        index >= WLAN_MAX_APS) {
        return -22;
    }
    *out = s_status.aps[index];
    return 0;
}

int wlan_set_enabled(int enabled) {
    enabled = enabled ? 1 : 0;
    if (s_status.enabled == enabled) {
        return 0;
    }
    s_status.enabled = enabled;
    if (!enabled) {
        s_status.scanning = 0;
        s_scan_pending = 0;
        s_status.scan_count = 0;
        s_status.selected_ap = -1;
        s_status.selected_ssid[0] = '\0';
        serial_puts("[wlan] disabled\n");
    } else {
        s_last_scan_tick = 0;
        s_auto_scan_logged = 0;
        serial_puts("[wlan] enabled\n");
    }
    return 0;
}

int wlan_set_auto_scan(int enabled) {
    s_status.auto_scan = enabled ? 1 : 0;
    return 0;
}

int wlan_connect(const char *ssid, const char *password) {
    (void)password;
    if (!ssid || ssid[0] == '\0') {
        return -22;
    }
    unsigned long len = strlen(ssid);
    if (len > WLAN_SSID_MAX) {
        return -22;
    }
    int found = -1;
    for (int i = 0; i < s_status.scan_count && i < WLAN_MAX_APS; i++) {
        if (strcmp(s_status.aps[i].ssid, ssid) == 0) {
            found = i;
            break;
        }
    }
    s_status.selected_ap = found;
    strncpy(s_status.selected_ssid, ssid, WLAN_SSID_MAX);
    s_status.selected_ssid[WLAN_SSID_MAX] = '\0';
    serial_puts("[wlan] connect ");
    serial_puts(s_status.selected_ssid);
    serial_puts("\n");
    return 0;
}

int wlan_disconnect(void) {
    s_status.selected_ap = -1;
    s_status.selected_ssid[0] = '\0';
    s_status.connected = 0;
    s_status.have_ip = 0;
    s_status.ip[0] = '\0';
    serial_puts("[wlan] disconnect\n");
    return 0;
}
