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

int watch_ui_page_count(void);
int watch_ui_current_page(void);
const char *watch_ui_page_name(int page);
int watch_ui_open_page(int page);
int watch_ui_open_page_name(const char *name);
int watch_ui_step_page(int delta);
int watch_ui_auto_enabled(void);
void watch_ui_set_auto(int enabled);

#endif /* OA_WATCH_UI_H */
