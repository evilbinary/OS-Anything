/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Shared LVGL 9.6.1 demo screen used by the host render test and EL0 app.
 */

#ifndef OA_LVGL_DEMO_H
#define OA_LVGL_DEMO_H

#include "lvgl/lvgl.h"

#define OA_LVGL_DEMO_WIDTH 320U
#define OA_LVGL_DEMO_HEIGHT 180U
#define OA_LVGL_DEMO_BUTTON_RGB 0x2458e6U
#define OA_LVGL_DEMO_FILL_RGB 0x65d9a7U
#define OA_LVGL_DEMO_BG_RGB 0x0b1930U

void oa_lvgl_demo_build(lv_display_t *disp);

#endif /* OA_LVGL_DEMO_H */
