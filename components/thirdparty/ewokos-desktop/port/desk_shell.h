/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Interactive EwokOS desktop shell rendered directly into the wasm
 * display-wasm framebuffer.  Layout, dock items and wallpaper follow the
 * upstream ewokos-desktop resources (/etc/desk/shell.json and
 * /usr/system/wallpapers/starwars.jpg), with pointer hit-testing driven by
 * input-wasm events.
 */

#ifndef OA_DESK_SHELL_H
#define OA_DESK_SHELL_H

#include "input.h"
#include "desk_port.h"

#ifdef __cplusplus
extern "C" {
#endif

int oa_desktop_shell_init(const char *config_path, const char *wallpaper_path);
int oa_desktop_shell_input(const input_event_t *ev);
int oa_desktop_shell_render(oa_desktop_display_t *disp);

#ifdef __cplusplus
}
#endif

#endif /* OA_DESK_SHELL_H */
