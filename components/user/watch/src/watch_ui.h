/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_WATCH_UI_H
#define OA_WATCH_UI_H

#include <stdint.h>

#include "lvgl/lvgl.h"

void watch_ui_build(lv_display_t *disp);
void watch_ui_update(void);
void watch_ui_rotate(uint32_t elapsed_ms);

#endif /* OA_WATCH_UI_H */
