/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch application: LVGL display/indev glue and main loop helpers.
 */

#include "watch_app.h"

#include "cst816s.h"
#include "lvgl/lvgl.h"
#include "serial.h"
#include "st7789.h"
#include "watch_time.h"
#include "watch_ui.h"

#define WATCH_DRAW_BUF_LINES 40
#define WATCH_DRAW_BUF_PIXELS (ST7789_WIDTH * WATCH_DRAW_BUF_LINES)

static uint16_t s_draw_buf[WATCH_DRAW_BUF_PIXELS];
static uint32_t s_ui_accum_ms;
static int s_inited;

void watch_lv_assert_hook(void) {
    serial_puts("[watch] lvgl assert\n");
    for (;;) {
    }
}

static void display_flush_cb(lv_display_t *disp, const lv_area_t *area,
                             uint8_t *px_map) {
    int32_t w = lv_area_get_width(area);
    int32_t h = lv_area_get_height(area);
    if (w > 0 && h > 0) {
        st7789_draw((uint16_t)area->x1, (uint16_t)area->y1, (uint16_t)w,
                    (uint16_t)h, (const uint16_t *)px_map);
    }
    lv_display_flush_ready(disp);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    static int32_t last_x;
    static int32_t last_y;
    uint16_t x = 0;
    uint16_t y = 0;
    int pressed = 0;
    if (cst816s_read(&x, &y, &pressed) == 0 && pressed) {
        if (x >= ST7789_WIDTH) {
            x = ST7789_WIDTH - 1;
        }
        if (y >= ST7789_HEIGHT) {
            y = ST7789_HEIGHT - 1;
        }
        last_x = x;
        last_y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
    data->point.x = last_x;
    data->point.y = last_y;
}

int watch_app_init(void) {
    if (s_inited) {
        return 0;
    }
    watch_time_init();
    lv_init();
    lv_display_t *disp = lv_display_create(ST7789_WIDTH, ST7789_HEIGHT);
    if (!disp) {
        return -1;
    }
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_buffers(disp, s_draw_buf, NULL, sizeof(s_draw_buf),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, display_flush_cb);
    lv_display_set_default(disp);

    lv_indev_t *indev = lv_indev_create();
    if (indev) {
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, touch_read_cb);
    }

    watch_ui_build(disp);
    watch_ui_update();
    s_inited = 1;
    return 0;
}

void watch_app_tick(uint32_t elapsed_ms) {
    if (!s_inited) {
        return;
    }
    lv_tick_inc(elapsed_ms);
    watch_time_advance(elapsed_ms);
    watch_ui_rotate(elapsed_ms);
    s_ui_accum_ms += elapsed_ms;
    if (s_ui_accum_ms >= 200U) {
        s_ui_accum_ms = 0;
        watch_ui_update();
    }
}

void watch_app_poll(void) {
    if (s_inited) {
        lv_timer_handler();
    }
}
