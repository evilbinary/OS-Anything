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
#define WLAN_PASSWORD_MAX 64
#define WLAN_COUNTRY_MAX 2
#define WLAN_BOARD_MAX 31
#define WLAN_MAC_LEN 6
#define WLAN_IP_MAX 16

typedef struct wlan_ap {
    char ssid[WLAN_SSID_MAX + 1];
    signed char rssi;
} wlan_ap_t;

/*
 * Service-owned configuration passed to the driver after parsing
 * /fat/etc/wlan.json.  Empty optional strings mean "use driver default";
 * ssid + psk enable automatic WPA2-PSK connection; width 0 defaults to 160;
 * he_allowed selects HE (1) or VHT-only (0).
 */
typedef struct wlan_config {
    char ssid[WLAN_SSID_MAX + 1];
    char psk[WLAN_PASSWORD_MAX + 1];
    char country[WLAN_COUNTRY_MAX + 1];
    char board[WLAN_BOARD_MAX + 1];
    unsigned char mac[WLAN_MAC_LEN];
    int mac_valid;
    unsigned int width;
    int he_allowed;
} wlan_config_t;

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
int wlan_set_config(const wlan_config_t *config);
void wlan_poll(void);
int wlan_scan_request(void);
int wlan_get_status(wlan_status_t *out);
int wlan_get_scan_result(int index, wlan_ap_t *out);
int wlan_set_enabled(int enabled);
int wlan_set_auto_scan(int enabled);
int wlan_connect(const char *ssid, const char *password);
int wlan_disconnect(void);

/* Raw Ethernet data path exposed by the EL0 WLAN service over net.v1. */
int wlan_net_open(const char *name);
int wlan_net_close(int dev);
int wlan_net_mac(int dev, unsigned char *buf);
int wlan_net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex);
int wlan_net_read(int dev, unsigned char *buf, unsigned int len);
int wlan_net_write(int dev, const unsigned char *buf, unsigned int len);
int wlan_net_info(int dev, unsigned int *info, unsigned int count);
int wlan_net_stats(int dev, unsigned int *stats, unsigned int count);

#endif /* OA_WLAN_H */
