/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * LVGL 9.6.1 watch UI: boot splash, animated clock face, app pages
 * (clock / stopwatch / calendar / calculator / WiFi settings / system) and
 * WiFi auto-scan status.  Touch interaction is kept for devices with CST816S;
 * pages rotate every 3 seconds only when auto-play is enabled (off by
 * default; controlled from the serial shell).
 */

#include "watch_ui.h"

#include <stdio.h>
#include <string.h>

#include "timer.h"
#include "watch_time.h"
#include "wlan.h"

#define WATCH_PAGE_MS 3000U
#define WATCH_SPLASH_MS 3000U
#define WATCH_WIFI_ROWS 3

#define COL_BG_TOP 0x0b1220
#define COL_BG_BOTTOM 0x03050a
#define COL_CARD 0x101827
#define COL_CARD_ALT 0x162033
#define COL_BORDER 0x1e293b
#define COL_TEXT 0xf8fafc
#define COL_MUTED 0x94a3b8
#define COL_DIM 0x64748b
#define COL_ACCENT 0x38bdf8
#define COL_ACCENT_SOFT 0x7dd3fc
#define COL_GREEN 0x34d399
#define COL_BLUE 0x2563eb
#define COL_BLUE_DARK 0x1e3a5f
#define COL_DANGER 0x991b1b

enum {
    PAGE_CLOCK = 0,
    PAGE_STOPWATCH,
    PAGE_CALENDAR,
    PAGE_CALC,
    PAGE_WIFI,
    PAGE_SYSTEM,
    PAGE_COUNT,
};

static const char *const s_page_names[PAGE_COUNT] = {
    "Clock", "Stopwatch", "Calendar", "Calculator", "WiFi", "System",
};

static lv_obj_t *s_pages[PAGE_COUNT];
static lv_obj_t *s_footer_label;
static char s_footer_text[32];
static int s_page;
static uint32_t s_rotate_accum;
static volatile int s_auto_rotate;
static volatile int s_req_page = -1;
static volatile int s_req_step;

/* ---- Boot splash ---- */
static lv_obj_t *s_splash;
static lv_obj_t *s_splash_arc_outer;
static lv_obj_t *s_splash_arc_inner;
static lv_obj_t *s_splash_bar;
static uint32_t s_splash_elapsed;
static int s_splash_active;

/* ---- Clock page ---- */
static lv_obj_t *s_arc;
static lv_obj_t *s_clock_label;
static lv_obj_t *s_seconds_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_badge_label;
static char s_clock_text[16];
static char s_seconds_text[16];
static char s_date_text[32];
static char s_badge_text[32];
static int s_last_arc_value = -1;

/* ---- Stopwatch page ---- */
static lv_obj_t *s_sw_label;
static char s_sw_text[24];
static unsigned long s_sw_base_ticks;

/* ---- Calendar page ---- */
static lv_obj_t *s_cal_month_label;
static lv_obj_t *s_cal_day_label;
static lv_obj_t *s_cal_weekday_label;
static lv_obj_t *s_cal_doy_label;
static char s_cal_month_text[32];
static char s_cal_day_text[8];
static char s_cal_weekday_text[16];
static char s_cal_doy_text[32];

/* ---- Calculator page ---- */
static lv_obj_t *s_calc_label;
static char s_calc_label_cache[24];
static char s_calc_show[24];
static long s_calc_value;
static long s_calc_acc;
static char s_calc_op;
static int s_calc_fresh;
static int s_calc_error;
static const char *const s_calc_keys[16] = {
    "7", "8", "9", "/",
    "4", "5", "6", "*",
    "1", "2", "3", "-",
    "C", "0", "=", "+",
};

/* ---- WiFi page ---- */
static lv_obj_t *s_wifi_status_label;
static lv_obj_t *s_wifi_ap_btn[WATCH_WIFI_ROWS];
static lv_obj_t *s_wifi_ap_label[WATCH_WIFI_ROWS];
static lv_obj_t *s_wifi_toggle_btn;
static lv_obj_t *s_wifi_toggle_label;
static lv_obj_t *s_wifi_auto_btn;
static lv_obj_t *s_wifi_auto_label;
static lv_obj_t *s_wifi_selected_label;
static char s_wifi_status_text[64];
static char s_wifi_ap_text[WATCH_WIFI_ROWS][64];
static char s_wifi_selected_text[48];
static char s_wifi_toggle_text[8];
static char s_wifi_auto_text[8];
static wlan_status_t s_snap;
static int s_last_wifi_enabled = -1;
static int s_last_wifi_auto = -1;
static int s_last_wifi_selected = -2;

/* ---- System page ---- */
static lv_obj_t *s_sys_label;
static char s_sys_text[192];
static lv_obj_t *s_auto_hint_label;
static char s_auto_hint_text[32];

static void update_label(lv_obj_t *label, char *cache, unsigned long cap,
                         const char *text) {
    if (!label || !text || cap == 0) {
        return;
    }
    if (cache[0] == '\0' && text[0] == '\0') {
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

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h,
                           uint32_t bg, int radius, uint32_t border) {
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_bg_color(card, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, border ? 1 : 0, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(border), 0);
    lv_obj_set_style_radius(card, radius, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_outline_width(card, 0, 0);
    lv_obj_set_style_shadow_width(card, 0, 0);
    return card;
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w, int h,
                             uint32_t bg, const char *text,
                             const lv_font_t *font, uint32_t fg,
                             lv_text_align_t align, int pad_top,
                             lv_event_cb_t cb, void *user,
                             lv_obj_t **out_label) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(COL_BG_TOP),
                              LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, h >= 28 ? 10 : 6, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_outline_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);

    lv_obj_t *label = make_label(btn, 0, pad_top, w, h - pad_top, font, fg,
                                 align);
    lv_obj_set_style_pad_left(label, align == LV_TEXT_ALIGN_LEFT ? 6 : 0, 0);
    lv_obj_set_style_pad_right(label, align == LV_TEXT_ALIGN_RIGHT ? 4 : 0, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(label, text);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }
    if (out_label) {
        *out_label = label;
    }
    return btn;
}

static lv_obj_t *make_page(lv_obj_t *scr) {
    lv_obj_t *page = lv_obj_create(scr);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(page, 0, 0);
    lv_obj_set_size(page, 240, 240);
    lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(page, 0, 0);
    lv_obj_set_style_radius(page, 0, 0);
    lv_obj_set_style_pad_all(page, 0, 0);
    lv_obj_set_style_outline_width(page, 0, 0);
    return page;
}

static void show_page(int page) {
    if (page < 0 || page >= PAGE_COUNT) {
        page = 0;
    }
    s_page = page;
    for (int i = 0; i < PAGE_COUNT; i++) {
        if (!s_pages[i]) {
            continue;
        }
        if (i == page) {
            lv_obj_remove_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%d/%d  %s", page + 1, PAGE_COUNT,
             s_page_names[page]);
    update_label(s_footer_label, s_footer_text, sizeof(s_footer_text), buf);
}

/* ---- Calculator logic ---- */
static void calc_reset(void) {
    s_calc_value = 0;
    s_calc_acc = 0;
    s_calc_op = 0;
    s_calc_fresh = 1;
    s_calc_error = 0;
    strcpy(s_calc_show, "0");
}

static void calc_sync_show(void) {
    if (s_calc_error) {
        strcpy(s_calc_show, "Error");
        return;
    }
    snprintf(s_calc_show, sizeof(s_calc_show), "%ld", s_calc_value);
}

static void calc_apply(void) {
    if (s_calc_op == 0) {
        return;
    }
    long result = s_calc_acc;
    if (s_calc_op == '+') {
        result = s_calc_acc + s_calc_value;
    } else if (s_calc_op == '-') {
        result = s_calc_acc - s_calc_value;
    } else if (s_calc_op == '*') {
        result = s_calc_acc * s_calc_value;
    } else if (s_calc_op == '/') {
        if (s_calc_value == 0) {
            s_calc_error = 1;
            s_calc_op = 0;
            calc_sync_show();
            return;
        }
        result = s_calc_acc / s_calc_value;
    }
    s_calc_value = result;
    s_calc_acc = result;
    s_calc_op = 0;
    calc_sync_show();
}

static void calc_key(int idx) {
    if (idx < 0 || idx >= 16) {
        return;
    }
    char key = s_calc_keys[idx][0];
    if (key >= '0' && key <= '9') {
        if (s_calc_error) {
            calc_reset();
        }
        if (s_calc_fresh) {
            s_calc_value = key - '0';
            s_calc_fresh = 0;
        } else if (s_calc_value < 100000000L) {
            s_calc_value = s_calc_value * 10L + (key - '0');
        }
        calc_sync_show();
        return;
    }
    if (key == 'C') {
        calc_reset();
        return;
    }
    if (key == '=') {
        if (s_calc_error) {
            calc_reset();
        } else if (s_calc_op != 0) {
            int had_op = s_calc_op != 0;
            calc_apply();
            if (had_op) {
                s_calc_fresh = 1;
            }
        } else {
            s_calc_fresh = 1;
        }
        return;
    }
    if (key == '+' || key == '-' || key == '*' || key == '/') {
        if (s_calc_error) {
            calc_reset();
        }
        if (s_calc_op != 0 && !s_calc_fresh) {
            calc_apply();
            if (s_calc_error) {
                return;
            }
            s_calc_acc = s_calc_value;
        }
        if (s_calc_op == 0) {
            s_calc_acc = s_calc_value;
        }
        s_calc_op = key;
        s_calc_fresh = 1;
    }
}

static void calc_key_cb(lv_event_t *e) {
    int idx = (int)(unsigned long)lv_event_get_user_data(e) - 1;
    calc_key(idx);
    watch_ui_update();
}

/* ---- WiFi callbacks ---- */
static void wifi_ap_cb(lv_event_t *e) {
    int idx = (int)(unsigned long)lv_event_get_user_data(e) - 1;
    wlan_status_t snap;
    if (wlan_get_status(&snap) == 0 && idx >= 0 && idx < snap.scan_count) {
        wlan_connect(snap.aps[idx].ssid, "");
    }
    watch_ui_update();
}

static void wifi_scan_cb(lv_event_t *e) {
    (void)e;
    wlan_scan_request();
    watch_ui_update();
}

static void wifi_clear_cb(lv_event_t *e) {
    (void)e;
    wlan_disconnect();
    watch_ui_update();
}

static void wifi_toggle_cb(lv_event_t *e) {
    (void)e;
    wlan_get_status(&s_snap);
    wlan_set_enabled(!s_snap.enabled);
    watch_ui_update();
}

static void wifi_auto_cb(lv_event_t *e) {
    (void)e;
    wlan_get_status(&s_snap);
    wlan_set_auto_scan(!s_snap.auto_scan);
    watch_ui_update();
}

static void stopwatch_reset_cb(lv_event_t *e) {
    (void)e;
    s_sw_base_ticks = (unsigned long)timer_ticks();
    watch_ui_update();
}

/* ---- Page builders ---- */
static void build_clock_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_CLOCK] = page;

    s_arc = lv_arc_create(page);
    lv_obj_set_pos(s_arc, 22, 2);
    lv_obj_set_size(s_arc, 196, 196);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(s_arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_arc, 0, 0);
    lv_obj_set_style_pad_all(s_arc, 0, 0);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(COL_BORDER), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(COL_ACCENT),
                               LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_arc, lv_color_hex(COL_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_arc, LV_OPA_COVER, LV_PART_KNOB);
    lv_arc_set_rotation(s_arc, 135);
    lv_arc_set_bg_angles(s_arc, 0, 270);
    lv_arc_set_range(s_arc, 0, 60);
    lv_arc_set_value(s_arc, 0);

    s_badge_label = make_label(page, 30, 18, 180, 18, &lv_font_montserrat_14,
                               COL_ACCENT_SOFT, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_badge_label, "WiFi: --");

    s_clock_label = make_label(page, 20, 62, 200, 52, &lv_font_montserrat_40,
                               COL_TEXT, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_clock_label, "--:--");

    s_seconds_label = make_label(page, 20, 116, 200, 24,
                                 &lv_font_montserrat_20, COL_ACCENT,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_seconds_label, ":--");

    s_date_label = make_label(page, 20, 144, 200, 20,
                              &lv_font_montserrat_16, COL_MUTED,
                              LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_date_label, "--- --- --, ----");
}

static void build_stopwatch_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_STOPWATCH] = page;

    lv_obj_t *title = make_label(page, 0, 6, 240, 24,
                                 &lv_font_montserrat_20, COL_TEXT,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(title, "Stopwatch");

    make_card(page, 18, 40, 204, 104, COL_CARD, 18, COL_BORDER);
    s_sw_label = make_label(page, 22, 58, 196, 48,
                            &lv_font_montserrat_40, COL_ACCENT,
                            LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_sw_label, "00:00.00");
    lv_obj_t *sub = make_label(page, 22, 110, 196, 18,
                               &lv_font_montserrat_14, COL_MUTED,
                               LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(sub, "AUTO RUNNING");

    lv_obj_t *hint = make_label(page, 0, 156, 240, 18,
                                &lv_font_montserrat_14, COL_DIM,
                                LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(hint, "Elapsed since boot");

    make_button(page, 70, 180, 100, 30, COL_BLUE_DARK, "RESET",
                &lv_font_montserrat_16, COL_ACCENT, LV_TEXT_ALIGN_CENTER, 5,
                stopwatch_reset_cb, 0, 0);
}

static void build_calendar_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_CALENDAR] = page;

    lv_obj_t *title = make_label(page, 0, 4, 240, 24,
                                 &lv_font_montserrat_20, COL_TEXT,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(title, "Calendar");

    s_cal_month_label = make_label(page, 0, 30, 240, 22,
                                   &lv_font_montserrat_16, COL_ACCENT_SOFT,
                                   LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_cal_month_label, "--- ----");

    make_card(page, 70, 56, 100, 100, COL_CARD, 50, COL_BORDER);
    s_cal_day_label = make_label(page, 70, 82, 100, 50,
                                 &lv_font_montserrat_40, COL_TEXT,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_cal_day_label, "--");

    s_cal_weekday_label = make_label(page, 0, 162, 240, 24,
                                     &lv_font_montserrat_20, COL_TEXT,
                                     LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_cal_weekday_label, "---");

    s_cal_doy_label = make_label(page, 0, 190, 240, 18,
                                 &lv_font_montserrat_14, COL_DIM,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_cal_doy_label, "Day -- of ---");
}

static void build_calc_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_CALC] = page;

    lv_obj_t *title = make_label(page, 0, 0, 240, 20,
                                 &lv_font_montserrat_16, COL_MUTED,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(title, "Calculator");

    make_card(page, 10, 20, 220, 38, COL_CARD, 10, COL_BORDER);
    s_calc_label = make_label(page, 16, 25, 208, 30,
                              &lv_font_montserrat_28, COL_TEXT,
                              LV_TEXT_ALIGN_RIGHT);
    s_calc_label_cache[0] = '\0';
    lv_label_set_long_mode(s_calc_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_calc_label, "0");
    calc_reset();

    for (int i = 0; i < 16; i++) {
        int col = i % 4;
        int row = i / 4;
        int x = 10 + col * 56;
        int y = 64 + row * 35;
        char key = s_calc_keys[i][0];
        uint32_t bg = COL_CARD_ALT;
        uint32_t fg = COL_TEXT;
        if (key == '=') {
            bg = COL_BLUE;
        } else if (key == 'C') {
            bg = COL_DANGER;
        } else if (key == '+' || key == '-' || key == '*' || key == '/') {
            bg = COL_BLUE_DARK;
            fg = COL_ACCENT_SOFT;
        }
        make_button(page, x, y, 52, 31, bg, s_calc_keys[i],
                    &lv_font_montserrat_16, fg, LV_TEXT_ALIGN_CENTER, 6,
                    calc_key_cb, (void *)(unsigned long)(i + 1), 0);
    }
}

static void build_wifi_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_WIFI] = page;

    lv_obj_t *title = make_label(page, 14, 2, 140, 22,
                                 &lv_font_montserrat_20, COL_TEXT,
                                 LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(title, "WiFi");

    s_wifi_status_label = make_label(page, 14, 24, 212, 16,
                                     &lv_font_montserrat_14, COL_MUTED,
                                     LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s_wifi_status_label, "starting...");

    for (int i = 0; i < WATCH_WIFI_ROWS; i++) {
        s_wifi_ap_btn[i] = make_button(
            page, 14, 42 + i * 21, 212, 19, COL_CARD_ALT, "",
            &lv_font_montserrat_14, COL_TEXT, LV_TEXT_ALIGN_LEFT, 2,
            wifi_ap_cb, (void *)(unsigned long)(i + 1), &s_wifi_ap_label[i]);
    }

    lv_obj_t *lbl = make_label(page, 14, 110, 140, 20,
                               &lv_font_montserrat_16, COL_TEXT,
                               LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(lbl, "WiFi");
    s_wifi_toggle_btn = make_button(
        page, 176, 108, 50, 24, COL_BLUE_DARK, "ON",
        &lv_font_montserrat_14, COL_TEXT, LV_TEXT_ALIGN_CENTER, 3,
        wifi_toggle_cb, 0, &s_wifi_toggle_label);

    lbl = make_label(page, 14, 136, 150, 20,
                     &lv_font_montserrat_16, COL_TEXT, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(lbl, "Auto Scan");
    s_wifi_auto_btn = make_button(
        page, 176, 134, 50, 24, COL_BLUE_DARK, "ON",
        &lv_font_montserrat_14, COL_TEXT, LV_TEXT_ALIGN_CENTER, 3,
        wifi_auto_cb, 0, &s_wifi_auto_label);

    s_wifi_selected_label = make_label(page, 14, 160, 212, 16,
                                       &lv_font_montserrat_14, COL_MUTED,
                                       LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s_wifi_selected_label, "Selected: none");

    make_button(page, 14, 180, 102, 30, COL_BLUE, "SCAN",
                &lv_font_montserrat_16, COL_TEXT, LV_TEXT_ALIGN_CENTER, 5,
                wifi_scan_cb, 0, 0);
    make_button(page, 124, 180, 102, 30, COL_CARD_ALT, "CLEAR",
                &lv_font_montserrat_16, COL_TEXT, LV_TEXT_ALIGN_CENTER, 5,
                wifi_clear_cb, 0, 0);
}

static void build_system_page(lv_obj_t *scr) {
    lv_obj_t *page = make_page(scr);
    s_pages[PAGE_SYSTEM] = page;

    lv_obj_t *title = make_label(page, 0, 4, 240, 24,
                                 &lv_font_montserrat_20, COL_TEXT,
                                 LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(title, "System");

    make_card(page, 14, 38, 212, 136, COL_CARD, 14, COL_BORDER);
    s_sys_label = make_label(page, 26, 46, 188, 124,
                             &lv_font_montserrat_14, COL_TEXT,
                             LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s_sys_label, "OS-Anything 0.1.0");

    s_auto_hint_label = make_label(page, 0, 186, 240, 18,
                                   &lv_font_montserrat_14, COL_DIM,
                                   LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_auto_hint_label, "Auto rotate OFF");
}

static lv_obj_t *make_ring(lv_obj_t *parent, int size, uint32_t track,
                           uint32_t accent, int width, int value) {
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_pos(arc, (240 - size) / 2, (240 - size) / 2);
    lv_obj_set_size(arc, size, size);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(arc, 0, 0);
    lv_obj_set_style_pad_all(arc, 0, 0);
    lv_obj_set_style_arc_color(arc, lv_color_hex(track), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_KNOB);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 360);
    lv_arc_set_value(arc, value);
    return arc;
}

static void build_splash(lv_obj_t *scr) {
    s_splash = lv_obj_create(scr);
    lv_obj_remove_flag(s_splash, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_splash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_splash, 0, 0);
    lv_obj_set_size(s_splash, 240, 240);
    lv_obj_set_style_bg_color(s_splash, lv_color_hex(0x08162e), 0);
    lv_obj_set_style_bg_grad_color(s_splash, lv_color_hex(0x010207), 0);
    lv_obj_set_style_bg_grad_dir(s_splash, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(s_splash, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_splash, 0, 0);
    lv_obj_set_style_radius(s_splash, 0, 0);
    lv_obj_set_style_pad_all(s_splash, 0, 0);
    lv_obj_set_style_outline_width(s_splash, 0, 0);

    s_splash_arc_outer =
        make_ring(s_splash, 204, 0x13213a, COL_ACCENT, 5, 112);
    s_splash_arc_inner =
        make_ring(s_splash, 176, 0x0d172a, COL_BLUE, 2, 236);
    lv_arc_set_rotation(s_splash_arc_inner, 180);

    lv_obj_t *tag = make_label(s_splash, 0, 40, 240, 18,
                               &lv_font_montserrat_14, COL_ACCENT_SOFT,
                               LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_letter_space(tag, 4, 0);
    lv_label_set_text(tag, "SYSTEM BOOT");

    lv_obj_t *glow2 = make_label(s_splash, 0, 92, 240, 52,
                                 &lv_font_montserrat_40, 0x1d4ed8,
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_letter_space(glow2, 6, 0);
    lv_label_set_text(glow2, "OSA");
    lv_obj_t *glow1 = make_label(s_splash, 0, 90, 240, 52,
                                 &lv_font_montserrat_40, 0x0ea5e9,
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_letter_space(glow1, 6, 0);
    lv_label_set_text(glow1, "OSA");
    lv_obj_t *logo = make_label(s_splash, 0, 88, 240, 52,
                                &lv_font_montserrat_40, COL_TEXT,
                                LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_letter_space(logo, 6, 0);
    lv_label_set_text(logo, "OSA");

    lv_obj_t *line = make_card(s_splash, 92, 141, 56, 3, COL_ACCENT, 2, 0);
    lv_obj_set_style_bg_grad_color(line, lv_color_hex(COL_BLUE), 0);
    lv_obj_set_style_bg_grad_dir(line, LV_GRAD_DIR_HOR, 0);

    lv_obj_t *sub = make_label(s_splash, 0, 150, 240, 26,
                               &lv_font_montserrat_20, 0xe2e8f0,
                               LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_letter_space(sub, 2, 0);
    lv_label_set_text(sub, "OS-Anything");

    lv_obj_t *footer = make_label(s_splash, 0, 198, 240, 16,
                                  &lv_font_montserrat_14, COL_DIM,
                                  LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(footer, "esp32-c3-watch  ·  v0.1.0");

    s_splash_bar = lv_bar_create(s_splash);
    lv_obj_set_pos(s_splash_bar, 60, 218);
    lv_obj_set_size(s_splash_bar, 120, 4);
    lv_obj_remove_flag(s_splash_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_splash_bar, lv_color_hex(0x13213a), 0);
    lv_obj_set_style_bg_opa(s_splash_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_splash_bar, 0, 0);
    lv_obj_set_style_radius(s_splash_bar, 2, 0);
    lv_obj_set_style_radius(s_splash_bar, 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_splash_bar, lv_color_hex(COL_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_splash_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_bar_set_range(s_splash_bar, 0, 100);
    lv_bar_set_value(s_splash_bar, 0, LV_ANIM_OFF);

    s_splash_elapsed = 0;
    s_splash_active = 1;
}

void watch_ui_build(lv_display_t *disp) {
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(COL_BG_BOTTOM), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_radius(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);

    build_clock_page(scr);
    build_stopwatch_page(scr);
    build_calendar_page(scr);
    build_calc_page(scr);
    build_wifi_page(scr);
    build_system_page(scr);

    s_footer_label = make_label(scr, 0, 220, 240, 16,
                                &lv_font_montserrat_14, COL_DIM,
                                LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_footer_label, "1/6  Clock");

    s_sw_base_ticks = 0;
    s_page = 0;
    s_rotate_accum = 0;
    s_auto_rotate = 0;
    s_req_page = -1;
    s_req_step = 0;
    show_page(PAGE_CLOCK);
    build_splash(scr);
}

void watch_ui_update(void) {
    char buf[64];
    char wd_short[4] = "---";
    char mon_short[4] = "---";
    wlan_get_status(&s_snap);

    /* ---- Clock page ---- */
    int year = 2026;
    unsigned month = 1, day = 1, hour = 0, minute = 0, second = 0, wday = 0;
    watch_time_parts(&year, &month, &day, &hour, &minute, &second, &wday);
    snprintf(buf, sizeof(buf), "%02u:%02u", hour, minute);
    update_label(s_clock_label, s_clock_text, sizeof(s_clock_text), buf);
    snprintf(buf, sizeof(buf), ":%02u", second);
    update_label(s_seconds_label, s_seconds_text, sizeof(s_seconds_text), buf);
    const char *wd = watch_time_weekday_name(wday);
    const char *mon = watch_time_month_name(month);
    for (int i = 0; i < 3; i++) {
        wd_short[i] = wd[i] ? wd[i] : ' ';
        mon_short[i] = mon[i] ? mon[i] : ' ';
    }
    wd_short[3] = '\0';
    mon_short[3] = '\0';
    snprintf(buf, sizeof(buf), "%s %s %u, %d", wd_short, mon_short, day, year);
    update_label(s_date_label, s_date_text, sizeof(s_date_text), buf);
    if (s_arc) {
        int arc_val = (int)second;
        if (arc_val != s_last_arc_value) {
            lv_arc_set_value(s_arc, arc_val);
            s_last_arc_value = arc_val;
        }
    }
    if (!s_snap.enabled) {
        snprintf(buf, sizeof(buf), "WiFi: OFF");
    } else if (s_snap.scanning) {
        snprintf(buf, sizeof(buf), "WiFi: scanning");
    } else {
        snprintf(buf, sizeof(buf), "WiFi: %d AP", s_snap.scan_count);
    }
    update_label(s_badge_label, s_badge_text, sizeof(s_badge_text), buf);

    /* ---- Stopwatch page ---- */
    unsigned long ticks = (unsigned long)timer_ticks();
    if (ticks < s_sw_base_ticks) {
        s_sw_base_ticks = 0;
    }
    unsigned long t = ticks - s_sw_base_ticks;
    unsigned int hz = timer_freq();
    if (hz == 0U) {
        hz = 100U;
    }
    unsigned long sec_total = t / hz;
    unsigned int cs = (unsigned int)((t % hz) * 100UL / hz);
    unsigned long minutes = sec_total / 60UL;
    unsigned long secs = sec_total % 60UL;
    if (minutes > 99UL) {
        minutes = 99UL;
    }
    snprintf(buf, sizeof(buf), "%02d:%02d.%02u", (int)minutes, (int)secs, cs);
    update_label(s_sw_label, s_sw_text, sizeof(s_sw_text), buf);

    /* ---- Calendar page ---- */
    snprintf(buf, sizeof(buf), "%s %d", mon, year);
    update_label(s_cal_month_label, s_cal_month_text,
                 sizeof(s_cal_month_text), buf);
    snprintf(buf, sizeof(buf), "%u", day);
    update_label(s_cal_day_label, s_cal_day_text, sizeof(s_cal_day_text), buf);
    update_label(s_cal_weekday_label, s_cal_weekday_text,
                 sizeof(s_cal_weekday_text), wd);
    unsigned doy = watch_time_day_of_year((unsigned)year, month, day);
    int leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    snprintf(buf, sizeof(buf), "Day %u of %d", doy, leap ? 366 : 365);
    update_label(s_cal_doy_label, s_cal_doy_text, sizeof(s_cal_doy_text), buf);

    /* ---- Calculator page ---- */
    calc_sync_show();
    update_label(s_calc_label, s_calc_label_cache, sizeof(s_calc_label_cache),
                 s_calc_show);

    /* ---- WiFi page ---- */
    if (!s_snap.enabled) {
        strcpy(buf, "WiFi disabled");
    } else if (s_snap.scanning) {
        strcpy(buf, "Scanning...");
    } else if (s_snap.scan_count > 0) {
        snprintf(buf, sizeof(buf), "Found %d networks", s_snap.scan_count);
    } else {
        strcpy(buf, "No networks");
    }
    update_label(s_wifi_status_label, s_wifi_status_text,
                 sizeof(s_wifi_status_text), buf);
    for (int i = 0; i < WATCH_WIFI_ROWS; i++) {
        if (i < s_snap.scan_count && s_snap.aps[i].ssid[0] != '\0') {
            snprintf(buf, sizeof(buf), "%s  %d dBm", s_snap.aps[i].ssid,
                     (int)s_snap.aps[i].rssi);
        } else {
            buf[0] = '\0';
        }
        update_label(s_wifi_ap_label[i], s_wifi_ap_text[i],
                     sizeof(s_wifi_ap_text[i]), buf);
        if (s_wifi_ap_btn[i] && i == s_snap.selected_ap &&
            s_last_wifi_selected != s_snap.selected_ap) {
            lv_obj_set_style_bg_color(s_wifi_ap_btn[i], lv_color_hex(COL_BLUE), 0);
        }
    }
    if (s_last_wifi_selected != s_snap.selected_ap) {
        for (int i = 0; i < WATCH_WIFI_ROWS; i++) {
            if (!s_wifi_ap_btn[i]) {
                continue;
            }
            uint32_t bg =
                (i == s_snap.selected_ap) ? COL_BLUE : COL_CARD_ALT;
            lv_obj_set_style_bg_color(s_wifi_ap_btn[i], lv_color_hex(bg), 0);
        }
        s_last_wifi_selected = s_snap.selected_ap;
    }
    if (s_snap.selected_ap >= 0 && s_snap.selected_ssid[0] != '\0') {
        snprintf(buf, sizeof(buf), "Selected: %s", s_snap.selected_ssid);
    } else {
        strcpy(buf, "Selected: none");
    }
    update_label(s_wifi_selected_label, s_wifi_selected_text,
                 sizeof(s_wifi_selected_text), buf);

    update_label(s_wifi_toggle_label, s_wifi_toggle_text,
                 sizeof(s_wifi_toggle_text), s_snap.enabled ? "ON" : "OFF");
    if (s_last_wifi_enabled != s_snap.enabled) {
        lv_obj_set_style_bg_color(
            s_wifi_toggle_btn,
            lv_color_hex(s_snap.enabled ? COL_GREEN : COL_CARD_ALT), 0);
        s_last_wifi_enabled = s_snap.enabled;
    }
    update_label(s_wifi_auto_label, s_wifi_auto_text,
                 sizeof(s_wifi_auto_text), s_snap.auto_scan ? "ON" : "OFF");
    if (s_last_wifi_auto != s_snap.auto_scan) {
        lv_obj_set_style_bg_color(
            s_wifi_auto_btn,
            lv_color_hex(s_snap.auto_scan ? COL_GREEN : COL_CARD_ALT), 0);
        s_last_wifi_auto = s_snap.auto_scan;
    }

    /* ---- System page ---- */
    unsigned long uptime_s = sec_total;
    unsigned long up_h = (uptime_s / 3600UL) % 100UL;
    unsigned long up_m = (uptime_s / 60UL) % 60UL;
    unsigned long up_s = uptime_s % 60UL;
    snprintf(buf, sizeof(buf), "WiFi %s / %d AP",
             s_snap.enabled ? "ON" : "OFF", s_snap.scan_count);
    char wifi_line[32];
    strcpy(wifi_line, buf);
    snprintf(buf, sizeof(buf),
             "OS-Anything 0.1.0\n"
             "Board  esp32-c3-watch\n"
             "LVGL   9.6.1\n"
             "Uptime %02d:%02d:%02d\n"
             "%s\n"
             "Apps   6 pages\n"
             "Touch  polling",
             (int)up_h, (int)up_m, (int)up_s, wifi_line);
    update_label(s_sys_label, s_sys_text, sizeof(s_sys_text), buf);
    update_label(s_auto_hint_label, s_auto_hint_text,
                 sizeof(s_auto_hint_text),
                 s_auto_rotate ? "Auto rotate ON (3s)" : "Auto rotate OFF");
}

int watch_ui_page_count(void) {
    return PAGE_COUNT;
}

int watch_ui_current_page(void) {
    return s_page;
}

const char *watch_ui_page_name(int page) {
    if (page < 0 || page >= PAGE_COUNT) {
        return "?";
    }
    return s_page_names[page];
}

int watch_ui_open_page(int page) {
    if (page < 0 || page >= PAGE_COUNT) {
        return -22;
    }
    s_req_step = 0;
    s_req_page = page;
    return 0;
}

int watch_ui_step_page(int delta) {
    if (delta == 0) {
        return -22;
    }
    s_req_page = -1;
    s_req_step = delta > 0 ? 1 : -1;
    return 0;
}

static int name_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca + ('a' - 'A'));
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb + ('a' - 'A'));
        }
        if (ca != cb) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

int watch_ui_open_page_name(const char *name) {
    if (!name) {
        return -22;
    }
    if (name[0] >= '1' && name[0] <= '6' && name[1] == '\0') {
        return watch_ui_open_page(name[0] - '1');
    }
    if (name_eq_ci(name, "next")) {
        return watch_ui_step_page(1);
    }
    if (name_eq_ci(name, "prev") || name_eq_ci(name, "previous")) {
        return watch_ui_step_page(-1);
    }
    if (name_eq_ci(name, "clock") || name_eq_ci(name, "watch")) {
        return watch_ui_open_page(PAGE_CLOCK);
    }
    if (name_eq_ci(name, "stopwatch") || name_eq_ci(name, "stop")) {
        return watch_ui_open_page(PAGE_STOPWATCH);
    }
    if (name_eq_ci(name, "calendar") || name_eq_ci(name, "cal")) {
        return watch_ui_open_page(PAGE_CALENDAR);
    }
    if (name_eq_ci(name, "calc") || name_eq_ci(name, "calculator")) {
        return watch_ui_open_page(PAGE_CALC);
    }
    if (name_eq_ci(name, "wifi") || name_eq_ci(name, "wlan")) {
        return watch_ui_open_page(PAGE_WIFI);
    }
    if (name_eq_ci(name, "system") || name_eq_ci(name, "sys")) {
        return watch_ui_open_page(PAGE_SYSTEM);
    }
    return -22;
}

int watch_ui_auto_enabled(void) {
    return s_auto_rotate ? 1 : 0;
}

void watch_ui_set_auto(int enabled) {
    s_auto_rotate = enabled ? 1 : 0;
}

static void consume_ui_requests(void) {
    int page = s_req_page;
    if (page >= 0) {
        s_req_page = -1;
        s_req_step = 0;
        if (page < PAGE_COUNT) {
            show_page(page);
            watch_ui_update();
            s_rotate_accum = 0;
        }
        return;
    }
    int step = s_req_step;
    if (step != 0) {
        s_req_step = 0;
        int next = (s_page + (step > 0 ? 1 : PAGE_COUNT - 1)) % PAGE_COUNT;
        show_page(next);
        watch_ui_update();
        s_rotate_accum = 0;
    }
}

void watch_ui_rotate(uint32_t elapsed_ms) {
    if (s_splash_active) {
        s_splash_elapsed += elapsed_ms;
        if (s_splash_elapsed >= WATCH_SPLASH_MS) {
            s_splash_active = 0;
            if (s_splash) {
                lv_obj_delete(s_splash);
                s_splash = 0;
                s_splash_arc_outer = 0;
                s_splash_arc_inner = 0;
                s_splash_bar = 0;
            }
            s_rotate_accum = 0;
            if (s_req_page >= 0 || s_req_step != 0) {
                consume_ui_requests();
            } else {
                show_page(PAGE_CLOCK);
                watch_ui_update();
            }
            return;
        }
        if (s_splash_arc_outer) {
            lv_arc_set_rotation(
                s_splash_arc_outer,
                (int32_t)((s_splash_elapsed * 360U) / WATCH_SPLASH_MS));
        }
        if (s_splash_arc_inner) {
            lv_arc_set_rotation(
                s_splash_arc_inner,
                180 - (int32_t)((s_splash_elapsed * 300U) / WATCH_SPLASH_MS));
        }
        if (s_splash_bar) {
            lv_bar_set_value(
                s_splash_bar,
                (int32_t)((s_splash_elapsed * 100U) / WATCH_SPLASH_MS),
                LV_ANIM_OFF);
        }
        s_rotate_accum = 0;
        return;
    }
    consume_ui_requests();
    if (!s_auto_rotate) {
        s_rotate_accum = 0;
        return;
    }
    s_rotate_accum += elapsed_ms;
    if (s_rotate_accum < WATCH_PAGE_MS) {
        return;
    }
    s_rotate_accum %= WATCH_PAGE_MS;
    show_page((s_page + 1) % PAGE_COUNT);
    watch_ui_update();
}
