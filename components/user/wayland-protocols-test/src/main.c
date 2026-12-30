/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <string.h>
#include <presentation-time-client-protocol.h>
#include <xdg-shell-client-protocol.h>

int main(void) {
    oa_puts("[wayland-protocols-test] start\n");
    char line[128];

    int xdg_ok = xdg_wm_base_interface.name != NULL &&
                 strcmp(xdg_wm_base_interface.name, "xdg_wm_base") == 0 &&
                 xdg_wm_base_interface.version == 7 &&
                 xdg_wm_base_interface.method_count == 4 &&
                 xdg_toplevel_interface.name != NULL &&
                 strcmp(xdg_toplevel_interface.name, "xdg_toplevel") == 0 &&
                 xdg_toplevel_interface.version == 7;
    oa_snprintf(line, sizeof(line),
                "[wayland-protocols-test] xdg_wm_base v%d\n",
                xdg_ok ? xdg_wm_base_interface.version : 0);
    oa_puts(line);

    int presentation_ok =
        wp_presentation_interface.name != NULL &&
        strcmp(wp_presentation_interface.name, "wp_presentation") == 0 &&
        wp_presentation_interface.version == 2 &&
        wp_presentation_feedback_interface.name != NULL &&
        strcmp(wp_presentation_feedback_interface.name,
               "wp_presentation_feedback") == 0;
    oa_snprintf(line, sizeof(line),
                "[wayland-protocols-test] wp_presentation v%d\n",
                presentation_ok ? wp_presentation_interface.version : 0);
    oa_puts(line);

    int all = xdg_ok && presentation_ok;
    oa_puts(all ? "[wayland-protocols-test] ok\n"
                : "[wayland-protocols-test] fail\n");
    return all ? 0 : 1;
}
