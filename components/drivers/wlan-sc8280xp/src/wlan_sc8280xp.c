/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / gaokun3 WCN6855 WLAN driver (wlan.v1).
 *
 * The controller owner state machine follows the Q8B EwokOS wcn net.drv:
 * PCIe4/MHI bring-up, QMI board calibration and CE setup, WMI ready/country
 * programming, passive scan, WPA2-PSK association and the data path all run
 * in this single EL0 process.  wlan.v1 calls feed the same serialized state
 * machine; wlan_poll() must be called periodically from the service loop.
 */

#include "wlan.h"
#include "wlan_ops.h"
#include "wcn_mhi.h"
#include "wcn_qmi.h"
#include "wcn_wmi.h"
#include "wcn_dp.h"
#include "wcn_sta.h"
#include "wcn_wpa.h"
#include "wcn_net.h"
#include "wcn_util.h"
#include "wcn_board.h"

#include "runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WLAN_AUTO_SCAN_INTERVAL_MS 30000u
#define WLAN_BOOT_DEADLINE_MS      45000u
#define WLAN_SCAN_DEADLINE_MS      30000u
#define WLAN_CONNECT_DEADLINE_MS   35000u

enum wlan_phase {
    PHASE_ATTACH,
    PHASE_BOOT,
    PHASE_IDLE,
    PHASE_SCAN,
    PHASE_CONNECT,
    PHASE_LINK,
    PHASE_RETRY,
};

static const char *const phase_names[] = {
    "attach", "boot", "idle", "scan", "connect", "link", "retry",
};

static enum wlan_phase phase = PHASE_ATTACH;
static uint64_t deadline_ms;
static uint64_t retry_at_ms;
static uint64_t scan_retry_at_ms;
static uint64_t boot_at_ms;
static uint64_t last_scan_ms;
static uint32_t scan_generation;
static uint8_t attached;
static uint8_t scan_requested;
static uint8_t connect_requested;
static uint8_t disconnect_requested;
static uint8_t restart_requested;
static uint8_t scan_was_linked;
static int status_error;

static char requested_ssid[WLAN_SSID_MAX + 1];
static char requested_password[65];
static char config_ssid[WLAN_SSID_MAX + 1];
static char config_password[WLAN_PASSWORD_MAX + 1];
static int config_has_profile;
static wlan_ap_t g_aps[WLAN_MAX_APS];
static int g_scan_count;
static int g_scanning;
static int g_enabled = 1;
static int g_auto_scan = 1;
static int g_selected_ap = -1;
static char g_selected_ssid[WLAN_SSID_MAX + 1];
static int g_profile_loaded;
static int g_scan_log_seq;
static int g_scan_log_details;
static int g_ready_logged;

static uint64_t now_ms(void) {
    return (uint64_t)rt_monotonic_ms();
}

static void clear_request(void) {
    memset(requested_ssid, 0, sizeof(requested_ssid));
    memset(requested_password, 0, sizeof(requested_password));
    connect_requested = 0;
}

static void capture_scan_results(void) {
    unsigned count = wcn_wmi_scan_count();
    if (count > WLAN_MAX_APS) {
        count = WLAN_MAX_APS;
    }
    memset(g_aps, 0, sizeof(g_aps));
    g_scan_count = 0;
    for (unsigned i = 0; i < count; i++) {
        const struct wcn_bss *bss = wcn_wmi_scan_bss(i);
        if (!bss) {
            continue;
        }
        wlan_ap_t *ap = &g_aps[g_scan_count++];
        size_t len = 0;
        while (len < WLAN_SSID_MAX && bss->ssid[len]) {
            len++;
        }
        memcpy(ap->ssid, bss->ssid, len);
        ap->ssid[len] = 0;
        int rssi = bss->rssi;
        if (rssi < -128) {
            rssi = -128;
        }
        if (rssi > 127) {
            rssi = 127;
        }
        ap->rssi = (signed char)rssi;
    }
    if (g_selected_ssid[0]) {
        for (int i = 0; i < g_scan_count; i++) {
            if (strcmp(g_aps[i].ssid, g_selected_ssid) == 0) {
                g_selected_ap = i;
                break;
            }
        }
    }
}

static void log_scan_results(void) {
    wcn_log("wcn: scan complete seq=%u aps=%d\n", scan_generation,
            g_scan_count);
    if (g_scan_log_seq == (int)scan_generation) {
        return;
    }
    if (!g_scan_log_details && scan_generation > 5) {
        return;
    }
    g_scan_log_seq = (int)scan_generation;
    g_scan_log_details = 0;
    for (int i = 0; i < g_scan_count; i++) {
        const struct wcn_bss *bss = wcn_wmi_scan_bss((unsigned)i);
        if (!bss) {
            continue;
        }
        char auth[24], cipher[16];
        wcn_wmi_describe(bss, auth, sizeof(auth), cipher, sizeof(cipher));
        char mac[18];
        wcn_format_mac(bss->bssid, mac, sizeof(mac));
        wcn_log("wcn: ap[%d] ssid=\"%s\" %s mhz=%u rssi=%d auth=%s cipher=%s\n",
                i, g_aps[i].ssid, mac, bss->mhz, bss->rssi, auth, cipher);
    }
}

static void apply_auto_profile(void) {
    if (g_profile_loaded) {
        return;
    }
    g_profile_loaded = 1;
    if (!config_has_profile) {
        return;
    }
    clear_request();
    strncpy(requested_ssid, config_ssid, WLAN_SSID_MAX);
    requested_ssid[WLAN_SSID_MAX] = 0;
    strncpy(requested_password, config_password, sizeof(requested_password) - 1);
    requested_password[sizeof(requested_password) - 1] = 0;
    strncpy(g_selected_ssid, requested_ssid, WLAN_SSID_MAX);
    g_selected_ssid[WLAN_SSID_MAX] = 0;
    connect_requested = 1;
    status_error = 0;
    wcn_log("wcn: auto profile loaded ssid=\"%s\"\n", requested_ssid);
}

static void retry_after(uint64_t now, uint32_t delay_ms, const char *why) {
    if (why) {
        wcn_log("wcn: controller restart from %s in %u ms: %s\n",
                phase_names[phase], delay_ms, why);
    }
    /* Re-apply the auto-connect profile after controller recovery so a
     * failed handshake does not silently turn later cycles into scan-only. */
    g_profile_loaded = 0;
    if (wcn_running()) {
        wcn_stop();
    }
    phase = PHASE_RETRY;
    retry_at_ms = now + delay_ms;
    g_scanning = 0;
}

static void radio_poll_locked(void) {
    uint64_t now = now_ms();

    if (!g_enabled) {
        if (wcn_running()) {
            wcn_stop();
        }
        phase = attached ? PHASE_BOOT : PHASE_ATTACH;
        g_scanning = 0;
        g_scan_count = 0;
        scan_requested = 0;
        disconnect_requested = 0;
        restart_requested = 0;
        clear_request();
        return;
    }

    if (disconnect_requested) {
        disconnect_requested = 0;
        restart_requested = 0;
        clear_request();
        scan_requested = 0;
        g_selected_ap = -1;
        g_selected_ssid[0] = 0;
        g_scanning = 0;
        wcn_wpa_forget();
        if (wcn_running()) {
            wcn_stop();
        }
        phase = attached ? PHASE_BOOT : PHASE_ATTACH;
        retry_at_ms = now + 1000;
        status_error = 0;
    }
    if (restart_requested) {
        restart_requested = 0;
        if (wcn_running()) {
            wcn_stop();
        }
        phase = attached ? PHASE_BOOT : PHASE_ATTACH;
        retry_at_ms = now;
    }
    if (phase == PHASE_RETRY) {
        if (now < retry_at_ms) {
            return;
        }
        phase = attached ? PHASE_BOOT : PHASE_ATTACH;
    }
    if (phase == PHASE_ATTACH) {
        if (now < retry_at_ms) {
            return;
        }
        if (wcn_attach()) {
            retry_at_ms = now + 5000;
            return;
        }
        attached = 1;
        phase = PHASE_BOOT;
        status_error = 0;
    }
    if (phase == PHASE_BOOT && !wcn_running()) {
        if (now < retry_at_ms) {
            return;
        }
        boot_at_ms = now;
        if (wcn_start()) {
            retry_after(now, 5000, "firmware boot");
            return;
        }
        deadline_ms = now_ms() + WLAN_BOOT_DEADLINE_MS;
    }
    if (wcn_running()) {
        wcn_poll();
    }
    now = now_ms();
    if (!wcn_running() && phase != PHASE_ATTACH && phase != PHASE_RETRY) {
        /* wcn_poll() stops the MHI engine on SYSERR/firmware fault.  Recover
         * immediately instead of waiting for the 35-45 s phase deadline. */
        retry_after(now, 3000, "controller stopped");
        return;
    }
    if (phase == PHASE_BOOT) {
        uint64_t progress = wcn_qmi_progress_ms();
        if (progress && progress + WLAN_BOOT_DEADLINE_MS > deadline_ms) {
            deadline_ms = progress + WLAN_BOOT_DEADLINE_MS;
        }
        if (wcn_wmi_failed() || now >= deadline_ms) {
            retry_after(now, 5000, wcn_wmi_failed()
                                         ? "WMI rejected a command or event"
                                         : "no WMI/DP ready in 45 s");
            return;
        }
        if (!wcn_wmi_ready() || !wcn_dp_ready()) {
            return;
        }
        phase = PHASE_IDLE;
        if (!g_ready_logged) {
            uint8_t mac[6] = {0};
            char text[18];
            wcn_wmi_mac(mac);
            wcn_format_mac(mac, text, sizeof(text));
            wcn_log("wcn: radio ready %u ms after the firmware load mac=%s\n",
                    (unsigned)(now - boot_at_ms), text);
            g_ready_logged = 1;
        }
        if (status_error < 0) {
            status_error = 0;
        }
    }
    if (phase == PHASE_IDLE) {
        apply_auto_profile();
        if (wcn_sta_link_ready()) {
            phase = PHASE_LINK;
            g_scanning = 0;
            return;
        }
        if (!scan_requested && !connect_requested &&
            !wcn_wpa_profile_ssid()[0]) {
            if (!g_auto_scan) {
                return;
            }
            if (last_scan_ms && now - last_scan_ms <
                                   WLAN_AUTO_SCAN_INTERVAL_MS) {
                return;
            }
            scan_requested = 1;
        }
        if (now < scan_retry_at_ms) {
            return;
        }
        if (wcn_wmi_scan()) {
            scan_retry_at_ms = now + 1000;
            return;
        }
        scan_was_linked = 0;
        phase = PHASE_SCAN;
        g_scanning = 1;
        deadline_ms = now + WLAN_SCAN_DEADLINE_MS;
        status_error = 0;
        scan_requested = 0;
        last_scan_ms = now;
        return;
    }
    if (phase == PHASE_SCAN) {
        if (wcn_wmi_failed() || now >= deadline_ms) {
            status_error = -1;
            retry_after(now, 5000, wcn_wmi_failed()
                                       ? "WMI failed during scan"
                                       : "scan did not complete in 30 s");
            return;
        }
        if (!wcn_wmi_scan_finished()) {
            return;
        }
        g_scanning = 0;
        scan_generation++;
        capture_scan_results();
        log_scan_results();
        if (scan_was_linked) {
            scan_was_linked = 0;
            phase = PHASE_LINK;
            return;
        }
        phase = PHASE_IDLE;
        if (connect_requested) {
            if (wcn_sta_join(requested_ssid, requested_password)) {
                clear_request();
                status_error = -2;
                scan_retry_at_ms = now + 5000;
                return;
            }
            clear_request();
        } else if (wcn_wpa_profile_ssid()[0]) {
            if (wcn_sta_resume()) {
                wcn_wpa_forget();
                return;
            }
        } else {
            return;
        }
        phase = PHASE_CONNECT;
        deadline_ms = now + WLAN_CONNECT_DEADLINE_MS;
        status_error = 0;
        return;
    }
    if (phase == PHASE_CONNECT) {
        if (wcn_sta_link_ready()) {
            phase = PHASE_LINK;
            status_error = 0;
            {
                char msg[64];
                snprintf(msg,sizeof(msg),"%u:wcn: link up ssid=\"%s\"",
                         (unsigned)now_ms(), wcn_sta_ssid());
                wcn_log_sync(msg);
            }
            return;
        }
        if (wcn_sta_failed() || now >= deadline_ms) {
            const char *why = wcn_sta_failed() ? wcn_sta_error()
                                               : "association did not complete in 35 s";
            wcn_wpa_forget();
            retry_after(now, 5000, why);
            status_error = -3;
        }
        return;
    }
    if (phase == PHASE_LINK) {
        if (!wcn_sta_link_ready()) {
            retry_after(now, 3000, wcn_sta_error());
        } else if (scan_requested && now >= scan_retry_at_ms) {
            if (wcn_wmi_scan()) {
                scan_retry_at_ms = now + 1000;
            } else {
                scan_requested = 0;
                scan_was_linked = 1;
                phase = PHASE_SCAN;
                g_scanning = 1;
                deadline_ms = now + WLAN_SCAN_DEADLINE_MS;
                last_scan_ms = now;
            }
        }
    }
}

int wlan_init(void) {
    memset(g_aps, 0, sizeof(g_aps));
    clear_request();
    phase = PHASE_ATTACH;
    attached = 0;
    scan_requested = 0;
    disconnect_requested = 0;
    restart_requested = 0;
    scan_was_linked = 0;
    deadline_ms = retry_at_ms = scan_retry_at_ms = boot_at_ms = 0;
    last_scan_ms = 0;
    scan_generation = 0;
    g_scan_count = 0;
    g_scanning = 0;
    g_enabled = 1;
    g_auto_scan = 1;
    g_selected_ap = -1;
    g_selected_ssid[0] = 0;
    g_profile_loaded = 0;
    g_scan_log_seq = 0;
    g_scan_log_details = 1;
    g_ready_logged = 0;
    status_error = 0;
    wcn_log("wlan: WCN6855 driver starting\n");
    return 0;
}

static int config_text_len(const char *text, unsigned long cap,
                           unsigned long *out_len) {
    if (!text || !out_len) {
        return -1;
    }
    for (unsigned long i = 0; i < cap; i++) {
        if (text[i] == 0) {
            *out_len = i;
            return 0;
        }
    }
    return -1;
}

int wlan_set_config(const wlan_config_t *config) {
    if (!config) {
        return -22;
    }
    unsigned width = config->width ? config->width : 160;
    if (width != 20 && width != 40 && width != 80 && width != 160) {
        return -22;
    }
    if (config->he_allowed != 0 && config->he_allowed != 1) {
        return -22;
    }
    unsigned long len = 0;
    if (config_text_len(config->ssid, sizeof(config->ssid), &len) != 0 ||
        config_text_len(config->psk, sizeof(config->psk), &len) != 0 ||
        config_text_len(config->country, sizeof(config->country), &len) != 0 ||
        config_text_len(config->board, sizeof(config->board), &len) != 0) {
        return -22;
    }
    if (config->ssid[0]) {
        if (!config->psk[0] || !wcn_ssid_is_valid(config->ssid) ||
            !wcn_credential_is_valid(config->psk)) {
            return -22;
        }
    } else if (config->psk[0]) {
        return -22;
    }
    if (wcn_sta_set_config_phy(width, config->he_allowed) != 0 ||
        wcn_wmi_set_config_country(config->country) != 0 ||
        wcn_wmi_set_config_mac(config->mac_valid ? config->mac : 0) != 0 ||
        wcn_board_set_config_variant(config->board) != 0) {
        return -22;
    }
    memset(config_ssid, 0, sizeof(config_ssid));
    memset(config_password, 0, sizeof(config_password));
    config_has_profile = 0;
    if (config->ssid[0]) {
        strncpy(config_ssid, config->ssid, WLAN_SSID_MAX);
        config_ssid[WLAN_SSID_MAX] = 0;
        strncpy(config_password, config->psk, WLAN_PASSWORD_MAX);
        config_password[WLAN_PASSWORD_MAX] = 0;
        config_has_profile = 1;
    }
    g_profile_loaded = 0;
    if (config_has_profile) {
        g_scan_log_details = 1;
        if (phase == PHASE_LINK || phase == PHASE_CONNECT ||
            wcn_sta_busy()) {
            restart_requested = 1;
        }
        apply_auto_profile();
        wcn_log("wlan: config applied ssid=\"%s\" width=%u phy=%s\n",
                config_ssid, width, config->he_allowed ? "he" : "vht");
    } else {
        clear_request();
        g_selected_ssid[0] = 0;
        g_selected_ap = -1;
        g_profile_loaded = 1;
        wcn_log("wlan: config applied scan-only width=%u phy=%s\n",
                width, config->he_allowed ? "he" : "vht");
    }
    return 0;
}

void wlan_poll(void) {
    radio_poll_locked();
}

int wlan_scan_request(void) {
    if (!g_enabled) {
        return -22;
    }
    g_scan_log_details = 1;
    scan_requested = 1;
    return 0;
}

int wlan_get_status(wlan_status_t *out) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->scanning = g_scanning;
    out->connected = (wcn_running() && wcn_sta_link_ready()) ? 1 : 0;
    out->have_ip = 0;
    out->time_synced = 0;
    out->scan_count = g_scan_count;
    out->enabled = g_enabled;
    out->auto_scan = g_auto_scan;
    out->scan_seq = (int)scan_generation;
    out->selected_ap = g_selected_ap;
    strncpy(out->selected_ssid, g_selected_ssid, WLAN_SSID_MAX);
    out->selected_ssid[WLAN_SSID_MAX] = 0;
    out->ip[0] = 0;
    memcpy(out->aps, g_aps, sizeof(g_aps));
    return 0;
}

int wlan_get_scan_result(int index, wlan_ap_t *out) {
    if (!out || index < 0 || index >= g_scan_count ||
        index >= WLAN_MAX_APS) {
        return -22;
    }
    *out = g_aps[index];
    return 0;
}

int wlan_set_enabled(int enabled) {
    enabled = enabled ? 1 : 0;
    if (g_enabled == enabled) {
        return 0;
    }
    g_enabled = enabled;
    if (!enabled) {
        scan_requested = 0;
        clear_request();
        disconnect_requested = 1;
        g_scanning = 0;
        g_scan_count = 0;
        g_selected_ap = -1;
        g_selected_ssid[0] = 0;
        wcn_log("wlan: disabled\n");
    } else {
        retry_at_ms = 0;
        wcn_log("wlan: enabled\n");
    }
    return 0;
}

int wlan_set_auto_scan(int enabled) {
    g_auto_scan = enabled ? 1 : 0;
    return 0;
}

int wlan_connect(const char *ssid, const char *password) {
    if (!g_enabled || !ssid || !password ||
        !wcn_ssid_is_valid(ssid) ||
        !wcn_credential_is_valid(password)) {
        return -22;
    }
    clear_request();
    strncpy(requested_ssid, ssid, WLAN_SSID_MAX);
    requested_ssid[WLAN_SSID_MAX] = 0;
    strncpy(requested_password, password, sizeof(requested_password) - 1);
    requested_password[sizeof(requested_password) - 1] = 0;
    strncpy(g_selected_ssid, requested_ssid, WLAN_SSID_MAX);
    g_selected_ssid[WLAN_SSID_MAX] = 0;
    g_selected_ap = -1;
    for (int i = 0; i < g_scan_count && i < WLAN_MAX_APS; i++) {
        if (strcmp(g_aps[i].ssid, requested_ssid) == 0) {
            g_selected_ap = i;
            break;
        }
    }
    g_scan_log_details = 1;
    connect_requested = 1;
    status_error = 0;
    if (phase == PHASE_LINK || phase == PHASE_CONNECT || wcn_sta_busy()) {
        restart_requested = 1;
    }
    wcn_log("wlan: connect request ssid=\"%s\"\n", requested_ssid);
    return 0;
}

int wlan_disconnect(void) {
    disconnect_requested = 1;
    return 0;
}

const oa_wlan_ops_t wlan_sc8280xp_ops = {
    .init = wlan_init,
    .set_config = wlan_set_config,
    .poll = wlan_poll,
    .scan_request = wlan_scan_request,
    .get_status = wlan_get_status,
    .get_scan_result = wlan_get_scan_result,
    .set_enabled = wlan_set_enabled,
    .set_auto_scan = wlan_set_auto_scan,
    .connect = wlan_connect,
    .disconnect = wlan_disconnect,
};

/*
 * Raw Ethernet data path used by the WLAN service's net.v1 IPC bridge.
 * These keep distinct names from the public net.v1 functions so that a
 * consumer app (whose build also compiles provider sources) keeps using the
 * libuser net.v1 IPC client instead of a second uninitialised driver copy.
 */
int wlan_net_open(const char *name) {
    (void)name;
    return 0;
}

int wlan_net_close(int dev) {
    return dev == 0 ? 0 : -22;
}

int wlan_net_mac(int dev, unsigned char *buf) {
    if (dev != 0 || !buf) {
        return -22;
    }
    wcn_wmi_mac(buf);
    return 0;
}

int wlan_net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    if (dev != 0) {
        return -22;
    }
    if (speed_mbps) {
        *speed_mbps = 0;
    }
    if (duplex) {
        *duplex = 1;
    }
    return wcn_sta_link_ready() ? 1 : 0;
}

int wlan_net_read(int dev, unsigned char *buf, unsigned int len) {
    if (dev != 0 || !buf || len == 0) {
        return -22;
    }
    int rc = wcn_net_read(buf, len);
    return rc == -11 ? 0 : rc; /* -11 is the internal "no frame yet" retry */
}

int wlan_net_write(int dev, const unsigned char *buf, unsigned int len) {
    if (dev != 0 || !buf || len == 0) {
        return -22;
    }
    return wcn_net_write_frame(buf, len);
}

int wlan_net_info(int dev, unsigned int *info, unsigned int count) {
    if (dev != 0 || (!info && count != 0)) {
        return -22;
    }
    unsigned int values[12] = {0};
    values[9] = wcn_sta_link_ready() ? 1u : 0u;
    values[10] = 0;
    values[11] = 1;
    if (count > 12) {
        count = 12;
    }
    for (unsigned int i = 0; i < count; i++) {
        info[i] = values[i];
    }
    return (int)count;
}

int wlan_net_stats(int dev, unsigned int *stats, unsigned int count) {
    if (dev != 0 || (!stats && count != 0)) {
        return -22;
    }
    unsigned int values[27] = {0};
    values[0] = wcn_net_rx_frames();
    values[1] = wcn_net_drop_frames();
    values[2] = wcn_net_tx_frames();
    (void)wcn_dp_counters(&values[3], 12);
    (void)wcn_sta_counters(&values[15], 12);
    if (count > 27) {
        count = 27;
    }
    for (unsigned int i = 0; i < count; i++) {
        stats[i] = values[i];
    }
    return (int)count;
}

#if !defined(OA_USER_MODE)
int net_open(const char *name) {
    return wlan_net_open(name);
}

int net_close(int dev) {
    return wlan_net_close(dev);
}

int net_mac(int dev, unsigned char *buf) {
    return wlan_net_mac(dev, buf);
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    return wlan_net_link(dev, speed_mbps, duplex);
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    return wlan_net_read(dev, buf, len);
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    return wlan_net_write(dev, buf, len);
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    return wlan_net_info(dev, info, count);
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    return wlan_net_stats(dev, stats, count);
}
#endif /* !OA_USER_MODE */