/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * wlan.v1 public ABI for wireless LAN drivers.
 */

#ifndef OA_WLAN_H
#define OA_WLAN_H

#define WLAN_MAX_APS 8
#define WLAN_SSID_MAX 32
#define WLAN_IP_MAX 16

typedef struct wlan_ap {
    char ssid[WLAN_SSID_MAX + 1];
    signed char rssi;
} wlan_ap_t;

typedef struct wlan_status {
    int scanning;
    int connected;
    int have_ip;
    int time_synced;
    int scan_count;
    int enabled;
    int auto_scan;
    int scan_seq;
    int selected_ap;
    char selected_ssid[WLAN_SSID_MAX + 1];
    char ip[WLAN_IP_MAX];
    wlan_ap_t aps[WLAN_MAX_APS];
} wlan_status_t;

int wlan_init(void);
void wlan_poll(void);
int wlan_scan_request(void);
int wlan_get_status(wlan_status_t *out);
int wlan_get_scan_result(int index, wlan_ap_t *out);
int wlan_set_enabled(int enabled);
int wlan_set_auto_scan(int enabled);
int wlan_connect(const char *ssid, const char *password);
int wlan_disconnect(void);

#endif /* OA_WLAN_H */
