/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_NET_ESP32C3_H
#define OA_NET_ESP32C3_H

#include <stdint.h>

#define NET_ESP32C3_MAX_APS 8

typedef struct net_esp32c3_ap {
    char ssid[33];
    signed char rssi;
} net_esp32c3_ap_t;

typedef struct net_esp32c3_status {
    int scan_mode;
    int scanning;
    int connected;
    int have_ip;
    int time_synced;
    int scan_count;
    char ip[16];
    net_esp32c3_ap_t aps[NET_ESP32C3_MAX_APS];
} net_esp32c3_status_t;

int net_esp32c3_init(void);
void net_esp32c3_request_scan(void);
void net_esp32c3_poll(void);
void net_esp32c3_snapshot(net_esp32c3_status_t *out);

#endif /* OA_NET_ESP32C3_H */
