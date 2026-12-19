/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * LVGL 9.6.1 watch UI: clock/date face, WiFi status button, WiFi panel with
 * AP list + BACK/SCAN buttons.
 */

#include "watch_ui.h"

#include <stdio.h>
#include <string.h>

#include "net_esp32c3.h"
#include "watch_time.h"

static lv_obj_t *s_clock_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_wifi_btn_label;
static lv_obj_t *s_panel;
static lv_obj_t *s_panel_status;
static lv_obj_t *s_ap_labels[NET_ESP32C3_MAX_APS];

static char s_clock_text[16];
static char s_date_text[32];
static char s_wifi_btn_text[32];
static char s_status_text[64];
static char s_ap_text[NET_ESP32C3_MAX_APS][64];
static net_esp32c3_status_t s_snap;

static void update_label(lv_obj_t *label, char *cache, unsigned long cap,
                         const char *text) {
    if (!label || !text || cap == 0) {
        return;
    }
    unsigned long len = 0;
    while (len + 1UL < cap && text[len]) {
        len++;
    }
    int same = 1;
    for (unsigned long i = 0; i < len; i++) {
        if (cache[i] != text[i]) {
            same = 0;
            break;
        }
    }
    if (same && cache[len] == '\0') {
        return;
    }
    for (unsigned long i = 0; i < len; i++) {
        cache[i] = text[i];
    }
    cache[len] = '\0';
    lv_label_set_text(label, cache);
}

static lv_obj_t *make_label(lv_obj_t *parent, int x, int y, int w, int h,
                            const lv_font_t *font, uint32_t color,
                            lv_text_align_t align) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, h);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, align, 0);
    lv_obj_set_style_bg_opa(label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(label, 0, 0);
    return label;
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w, int h,
                             uint32_t bg, const char *text,
                             lv_event_cb_t cb) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x0f172a), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_outline_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);

    lv_obj_t *label = make_label(btn, 0, 8, w, 20, &lv_font_montserrat_16,
                                 0xf8fafc, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(label, text);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    }
    return btn;
}

static void back_cb(lv_event_t *e) {
    (void)e;
    if (s_panel) {
        lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static void open_panel_cb(lv_event_t *e) {
    (void)e;
    if (s_panel) {
        lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static void scan_cb(lv_event_t *e) {
    (void)e;
    net_esp32c3_request_scan();
}

void watch_ui_build(lv_display_t *disp) {
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x05070c), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_radius(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);

    s_clock_label = make_label(scr, 0, 52, 240, 52, &lv_font_montserrat_40,
                               0xf8fafc, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_clock_label, "--:--:--");

    s_date_label = make_label(scr, 0, 108, 240, 22, &lv_font_montserrat_16,
                              0x94a3b8, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_date_label, "---- -- --");

    lv_obj_t *wifi_btn = lv_button_create(scr);
    lv_obj_set_pos(wifi_btn, 36, 150);
    lv_obj_set_size(wifi_btn, 168, 42);
    lv_obj_remove_flag(wifi_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(wifi_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(wifi_btn, lv_color_hex(0x162033), 0);
    lv_obj_set_style_bg_opa(wifi_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(wifi_btn, lv_color_hex(0x1e3a5f), LV_STATE_PRESSED);
    lv_obj_set_style_radius(wifi_btn, 14, 0);
    lv_obj_set_style_border_width(wifi_btn, 1, 0);
    lv_obj_set_style_border_color(wifi_btn, lv_color_hex(0x334155), 0);
    lv_obj_set_style_outline_width(wifi_btn, 0, 0);
    lv_obj_set_style_shadow_width(wifi_btn, 0, 0);
    lv_obj_set_style_pad_all(wifi_btn, 0, 0);
    s_wifi_btn_label = make_label(wifi_btn, 0, 11, 168, 22,
                                  &lv_font_montserrat_16, 0x7dd3fc,
                                  LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_wifi_btn_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_wifi_btn_label, "WiFi: ...");
    lv_obj_add_event_cb(wifi_btn, open_panel_cb, LV_EVENT_CLICKED, NULL);

    s_panel = lv_obj_create(scr);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_set_size(s_panel, 240, 240);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(0x0b1220), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_panel, 0, 0);
    lv_obj_set_style_radius(s_panel, 0, 0);
    lv_obj_set_style_pad_all(s_panel, 0, 0);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *title = make_label(s_panel, 16, 4, 208, 24,
                                 &lv_font_montserrat_20, 0xf8fafc,
                                 LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(title, "WiFi");

    s_panel_status = make_label(s_panel, 16, 30, 208, 18,
                                &lv_font_montserrat_14, 0x94a3b8,
                                LV_TEXT_ALIGN_LEFT);
    lv_label_set_long_mode(s_panel_status, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_panel_status, "starting...");

    for (int i = 0; i < NET_ESP32C3_MAX_APS; i++) {
        lv_obj_t *row = make_label(s_panel, 16, 52 + i * 17, 208, 16,
                                   &lv_font_montserrat_14, 0xcbd5e1,
                                   LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(row, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(row, "");
        s_ap_labels[i] = row;
    }

    make_button(s_panel, 16, 200, 98, 34, 0x334155, "BACK", back_cb);
    make_button(s_panel, 126, 200, 98, 34, 0x2563eb, "SCAN", scan_cb);
}

void watch_ui_update(void) {
    char buf[64];
    char date[16];
    char clock[16];
    watch_time_format(date, sizeof(date), clock, sizeof(clock));
    update_label(s_clock_label, s_clock_text, sizeof(s_clock_text), clock);
    update_label(s_date_label, s_date_text, sizeof(s_date_text), date);

    net_esp32c3_snapshot(&s_snap);

    if (s_snap.scan_mode) {
        if (s_snap.scanning) {
            snprintf(buf, sizeof(buf), "scanning...");
        } else if (s_snap.scan_count > 0) {
            snprintf(buf, sizeof(buf), "found %d AP", s_snap.scan_count);
        } else {
            snprintf(buf, sizeof(buf), "scan mode");
        }
    } else if (s_snap.connected && s_snap.have_ip) {
        snprintf(buf, sizeof(buf), "connected %s", s_snap.ip);
    } else {
        snprintf(buf, sizeof(buf), "connecting...");
    }
    update_label(s_panel_status, s_status_text, sizeof(s_status_text), buf);

    if (s_snap.scan_mode) {
        if (s_snap.scanning) {
            snprintf(buf, sizeof(buf), "WiFi: scanning");
        } else if (s_snap.scan_count > 0) {
            snprintf(buf, sizeof(buf), "WiFi: %d AP", s_snap.scan_count);
        } else {
            snprintf(buf, sizeof(buf), "WiFi: scan");
        }
    } else if (s_snap.connected && s_snap.have_ip) {
        snprintf(buf, sizeof(buf), "WiFi: connected");
    } else {
        snprintf(buf, sizeof(buf), "WiFi: connecting");
    }
    update_label(s_wifi_btn_label, s_wifi_btn_text, sizeof(s_wifi_btn_text), buf);

    for (int i = 0; i < NET_ESP32C3_MAX_APS; i++) {
        if (i < s_snap.scan_count && s_snap.aps[i].ssid[0] != '\0') {
            snprintf(buf, sizeof(buf), "%s  %d dBm", s_snap.aps[i].ssid,
                     (int)s_snap.aps[i].rssi);
        } else {
            buf[0] = '\0';
        }
        update_label(s_ap_labels[i], s_ap_text[i], sizeof(s_ap_text[i]), buf);
    }
}
