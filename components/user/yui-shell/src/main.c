/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * YUI Shell desktop app: JSON + JS desktop with wallpaper, top menu bar,
 * right-side status icons, bottom dock and JS-driven interactions.
 */

#include "libuser.h"
#include "yui_port.h"

#include "backend.h"
#include "focus.h"
#include "layer.h"
#include "layer_update.h"

#include <string.h>

#define UI_W 1280
#define UI_H 720

static void log_write_all(const char *text, unsigned long len) {
    while (len > 0) {
        long n = oa_write(1, text, len);
        if (n > 0) {
            text += n;
            len -= (unsigned long)n;
        } else {
            oa_sleep_ms(1);
        }
    }
}

static void log_line(const char *text) {
    if (!text) {
        return;
    }
    log_write_all(text, (unsigned long)strlen(text));
}

static void log_value(const char *prefix, long value) {
    char buf[128];
    int n = oa_snprintf(buf, sizeof(buf), "%s%ld\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static void log_hex(const char *prefix, unsigned int value) {
    char buf[128];
    int n = oa_snprintf(buf, sizeof(buf), "%s%x\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static int file_available(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static void wait_for_assets(void) {
    for (int i = 0; i < 500; i++) {
        if (file_available("/apps/yui-shell/ui.json") &&
            file_available("/apps/yui-shell/shell.js")) {
            return;
        }
        oa_sleep_ms(20);
    }
}

static void tap_layer(const char *id) {
    int x = 0, y = 0, w = 0, h = 0;
    oa_yui_layer_rect(id, &x, &y, &w, &h);
    oa_yui_tap(x + w / 2, y + h / 2);
}

int main(void) {
    static const char *required_ids[] = {
        "wallpaper", "menubar", "brand_app", "tray_time",
        "tray_wifi", "tray_volume", "tray_battery", "tray_bluetooth",
        "tray_battery_text", "dock",
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_settings", "quick_panel"
    };

    log_line("[yui-shell] start\n");
    wait_for_assets();

    int rc = oa_yui_load_theme("/apps/yui-shell/mocha.json");
    log_value("[yui-shell] theme load rc=", rc);
    if (rc == 0) {
        rc = oa_yui_set_theme("mocha");
        log_value("[yui-shell] theme set rc=", rc);
    }

    rc = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        rc = oa_yui_init_file_backend("/apps/yui-shell/ui.json",
                                      OA_YUI_BACKEND_XCLIENT, UI_W, UI_H,
                                      NULL, 0, NULL, "YUI Shell");
        if (rc == 0) {
            break;
        }
        oa_sleep_ms(20);
    }
    if (rc != 0) {
        log_value("[yui-shell] init failed=", rc);
        return 1;
    }
    log_line("[yui-shell] backend xclient\n");

    Layer *root = oa_yui_root();
    if (!root || !root->font || !root->font->default_font) {
        log_line("[yui-shell] ttf font failed\n");
        return 1;
    }
    log_line("[yui-shell] ttf font ok\n");

    int total = (int)(sizeof(required_ids) / sizeof(required_ids[0]));
    int found = 0;
    for (int i = 0; i < total; i++) {
        if (oa_yui_find_layer(required_ids[i])) {
            found++;
        } else {
            log_line("[yui-shell] missing ");
            log_line(required_ids[i]);
            log_line("\n");
        }
    }
    log_value("[yui-shell] layers=", found);
    if (found != total) {
        log_line("[yui-shell] layer check failed\n");
        return 1;
    }

    oa_yui_render();

    Layer *wallpaper = oa_yui_find_layer("wallpaper");
    if (!wallpaper || !wallpaper->texture) {
        log_line("[yui-shell] wallpaper missing\n");
        return 1;
    }
    int tw = 0, th = 0;
    backend_query_texture(wallpaper->texture, NULL, NULL, &tw, &th);
    log_value("[yui-shell] wallpaper image=", (tw > 0 && th > 0) ? 1 : 0);
    log_value("[yui-shell] wallpaper layer w=", wallpaper->rect.w);
    log_value("[yui-shell] wallpaper layer h=", wallpaper->rect.h);
    if (tw <= 0 || th <= 0 || wallpaper->rect.w != UI_W ||
        wallpaper->rect.h != UI_H) {
        log_line("[yui-shell] wallpaper size mismatch\n");
        return 1;
    }
    log_line("[yui-shell] wallpaper ok\n");

    /* Verify the JS module ran onLoad and updated JSON initial values. */
    Layer *brand = oa_yui_find_layer("brand_app");
    Layer *battery_text = oa_yui_find_layer("tray_battery_text");
    int js_onload = brand && brand->text &&
                    strcmp(brand->text, "YUI Desktop") == 0 &&
                    battery_text && battery_text->text &&
                    strcmp(battery_text->text, "82%") == 0;
    log_value("[yui-shell] js onload=", js_onload);
    if (!js_onload) {
        log_line("[yui-shell] js onload failed\n");
        return 1;
    }

    unsigned long accent = oa_yui_count_color(0x89b4faU);
    log_value("[yui-shell] accent pixels=", (long)accent);
    if (accent < 4) {
        log_line("[yui-shell] pixels failed\n");
        return 1;
    }
    log_line("[yui-shell] pixels ok\n");

    /* JS dock click updates the top-bar active app label. */
    tap_layer("dock_terminal");
    int dock_ok = brand->text && strcmp(brand->text, "Terminal") == 0;
    log_line("[yui-shell] dock js=");
    log_line(dock_ok ? brand->text : "?");
    log_line("\n");
    if (!dock_ok) {
        log_line("[yui-shell] dock js failed\n");
        return 1;
    }
    log_line("[yui-shell] dock ok\n");
    layer_set_text(brand, "YUI Desktop");
    mark_layer_dirty(brand, DIRTY_TEXT);

    /* JS tray click toggles the quick settings panel. */
    Layer *panel = oa_yui_find_layer("quick_panel");
    tap_layer("tray_wifi");
    int panel_open = panel && panel->visible == VISIBLE;
    log_value("[yui-shell] tray panel open=", panel_open);
    if (!panel_open) {
        log_line("[yui-shell] tray panel failed\n");
        return 1;
    }
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    rc = oa_yui_screenshot_png("/ext2/yui-shell-panel.png");
    log_value("[yui-shell] panel screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] panel screenshot failed\n");
        return 1;
    }
    tap_layer("tray_wifi");
    int panel_closed = panel && panel->visible == IN_VISIBLE;
    log_value("[yui-shell] tray panel closed=", panel_closed);
    if (!panel_closed) {
        log_line("[yui-shell] tray panel close failed\n");
        return 1;
    }
    log_line("[yui-shell] tray ok\n");

    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    log_hex("[yui-shell] checksum=", oa_yui_checksum());
    rc = oa_yui_screenshot_png("/ext2/yui-shell.png");
    log_value("[yui-shell] screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] screenshot failed\n");
        return 1;
    }

    for (int i = 0; i < 3; i++) {
        oa_yui_tick();
        oa_sleep_ms(20);
    }

    oa_yui_shutdown();
    log_line("[yui-shell] done\n");
    return 0;
}
