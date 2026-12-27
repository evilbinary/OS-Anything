/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal wlan.v1 driver ops adapter (direct binding).
 */

#ifndef OA_WLAN_OPS_H
#define OA_WLAN_OPS_H

#include "wlan.h"

typedef struct oa_wlan_ops {
    int (*init)(void);
    int (*set_config)(const wlan_config_t *config);
    void (*poll)(void);
    int (*scan_request)(void);
    int (*get_status)(wlan_status_t *out);
    int (*get_scan_result)(int index, wlan_ap_t *out);
    int (*set_enabled)(int enabled);
    int (*set_auto_scan)(int enabled);
    int (*connect)(const char *ssid, const char *password);
    int (*disconnect)(void);
} oa_wlan_ops_t;

#endif /* OA_WLAN_OPS_H */
