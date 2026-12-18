/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * LVGL 9.6.1 demo screen: panels, labels, progress bar and buttons rendered
 * with software draw and the built-in Montserrat 14 font.
 */

#include "lvgl_demo.h"

static lv_obj_t *demo_box(lv_obj_t *parent, int x, int y, int w, int h,
                          uint32_t bg, uint32_t border, int border_width,
                          int radius) {
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    if (border_width > 0) {
        lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
        lv_obj_set_style_border_width(obj, border_width, 0);
        lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    }
    if (radius > 0) {
        lv_obj_set_style_radius(obj, radius, 0);
    }
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    return obj;
}

static lv_obj_t *demo_label(lv_obj_t *parent, const char *text, int x, int y,
                            uint32_t color) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_remove_style_all(label);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    return label;
}

void oa_lvgl_demo_build(lv_display_t *disp) {
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(OA_LVGL_DEMO_BG_RGB), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* Top header bar. */
    demo_box(scr, 0, 0, (int)OA_LVGL_DEMO_WIDTH, 30, 0x13284a, 0, 0, 0);
    demo_label(scr, "LVGL 9.6.1  /  OS-Anything", 12, 7, 0x7dd3fc);

    /* Main card. */
    demo_box(scr, 16, 40, 288, 118, 0x16233b, 0x263654, 1, 12);
    demo_label(scr, "LVGL port via libuser", 30, 51, 0xedf3ff);
    demo_label(scr, "microkernel + kernel-posix", 30, 70, 0x9fb0cd);
    demo_label(scr, "render progress  72%", 30, 89, 0x9fb0cd);

    lv_obj_t *bar = lv_bar_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, 30, 104);
    lv_obj_set_size(bar, 260, 12);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x1b2e56), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(OA_LVGL_DEMO_FILL_RGB),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 6, LV_PART_INDICATOR);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 72, LV_ANIM_OFF);

    /* Primary button. */
    lv_obj_t *button = lv_button_create(scr);
    lv_obj_remove_style_all(button);
    lv_obj_set_pos(button, 30, 124);
    lv_obj_set_size(button, 112, 24);
    lv_obj_set_style_bg_color(button, lv_color_hex(OA_LVGL_DEMO_BUTTON_RGB), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(button, 6, 0);
    lv_obj_t *button_label = lv_label_create(button);
    lv_obj_remove_style_all(button_label);
    lv_obj_set_style_text_font(button_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(button_label, lv_color_hex(0xffffff), 0);
    lv_label_set_text(button_label, "RUN DEMO");
    lv_obj_center(button_label);

    /* Accent badge 1: MOSS. */
    lv_obj_t *badge = demo_box(scr, 152, 124, 72, 24, 0x40203a, 0xf39ac6, 1, 6);
    lv_obj_t *badge_label = lv_label_create(badge);
    lv_obj_remove_style_all(badge_label);
    lv_obj_set_style_text_font(badge_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(badge_label, lv_color_hex(0xf39ac6), 0);
    lv_label_set_text(badge_label, "MOSS");
    lv_obj_center(badge_label);

    /* Accent badge 2: OK. */
    lv_obj_t *badge2 = demo_box(scr, 234, 124, 56, 24, 0x1b2e56, 0x65d9a7, 1, 6);
    lv_obj_t *badge2_label = lv_label_create(badge2);
    lv_obj_remove_style_all(badge2_label);
    lv_obj_set_style_text_font(badge2_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(badge2_label, lv_color_hex(0x65d9a7), 0);
    lv_label_set_text(badge2_label, "OK");
    lv_obj_center(badge2_label);

    demo_label(scr, "rendered by LVGL software draw", 16, 162, 0x5d6b84);
}
