/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Lightweight EwokOS desktop application windows opened from the wasm Dock:
 * Finder, Terminal, Music, Video, Studio 3D, Prism, Weather, Settings, Hello
 * and Task Manager.  Each window is drawn directly into the shared wasm
 * framebuffer and keeps its state across input-driven desktop re-entries.
 */

#ifndef OA_DESK_APPS_H
#define OA_DESK_APPS_H

#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

void oa_desk_apps_init(void);
void oa_desk_apps_open(const char *app_id, const char *label, const char *icon,
                       int screen_w, int screen_h);
int oa_desk_apps_is_open(const char *app_id);
void oa_desk_apps_close_all(void);

void oa_desk_apps_draw(gfx_t *g, int light_mode);
int oa_desk_apps_pointer_down(int x, int y);
int oa_desk_apps_pointer_move(int x, int y, int down);
void oa_desk_apps_pointer_up(int x, int y);

#ifdef __cplusplus
}
#endif

#endif /* OA_DESK_APPS_H */
