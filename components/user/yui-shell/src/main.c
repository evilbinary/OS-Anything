/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * YUI Shell desktop app: JSON + JS desktop with wallpaper, top menu bar,
 * right-side status icons, bottom dock, dynamic app registry, local App Store
 * and seven built-in apps loaded from their own JSON + JS pages.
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
    char buf[192];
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
            file_available("/apps/yui-shell/shell.js") &&
            file_available("/apps/yui-shell/registry.js")) {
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

static int ui_text_equals(const char *id, const char *expect) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->text && strcmp(l->text, expect) == 0;
}

static int ui_text_contains(const char *id, const char *needle) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->text && strstr(l->text, needle) != NULL;
}

static int ui_text_nonempty(const char *id) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->text && l->text[0] != '\0';
}

static int ui_text_copy(const char *id, char *out, size_t cap) {
    Layer *l = oa_yui_find_layer(id);
    if (!out || cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!l || !l->text) {
        return 0;
    }
    strncpy(out, l->text, cap - 1);
    out[cap - 1] = '\0';
    return 1;
}

static int ui_visible(const char *id) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->visible == VISIBLE;
}

static int ui_layer_exists(const char *id) {
    return oa_yui_find_layer(id) != NULL;
}

static int save_shot(const char *name) {
    char path[128];
    char prefix[128];
    oa_snprintf(path, sizeof(path), "/ext2/yui-shell-%s.png", name);
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    int rc = oa_yui_screenshot_png(path);
    oa_snprintf(prefix, sizeof(prefix), "[yui-shell] shot %s rc=", name);
    log_value(prefix, rc);
    return rc;
}

static int close_app_checked(void) {
    tap_layer("win_close");
    oa_yui_render();
    Layer *win = oa_yui_find_layer("app_window");
    return win && win->visible == IN_VISIBLE &&
           ui_text_equals("brand_app", "YUI Desktop");
}

int main(void) {
    static const char *required_ids[] = {
        "wallpaper", "menubar", "brand_app", "tray_time",
        "tray_wifi", "tray_volume", "tray_battery", "tray_bluetooth",
        "tray_battery_text", "dock",
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_store", "dock_settings",
        "quick_panel",
        "dock_active_bg", "dock_dot_0", "dock_dot_1", "dock_dot_2",
        "dock_dot_3", "dock_dot_4", "dock_dot_5", "dock_dot_6",
        "dock_dot_7",
        "app_window", "app_outlet", "win_badge", "win_badge_text",
        "win_title", "win_subtitle", "win_close",
        "win_dot_r", "win_dot_y", "win_dot_g", "win_divider"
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

    /* Verify JS registry + onLoad updated JSON initial values. */
    int js_onload = ui_text_equals("brand_app", "YUI Desktop") &&
                    ui_text_equals("tray_battery_text", "82%");
    log_value("[yui-shell] js onload=", js_onload);
    if (!js_onload) {
        log_line("[yui-shell] js onload failed\n");
        return 1;
    }

    /* ---------------- Files ---------------- */
    tap_layer("dock_files");
    oa_yui_render();
    unsigned long accent = oa_yui_count_color(0x89b4faU);
    log_value("[yui-shell] accent pixels=", (long)accent);
    if (accent < 4) {
        log_line("[yui-shell] pixels failed\n");
        return 1;
    }
    log_line("[yui-shell] pixels ok\n");

    int files_ok = ui_text_equals("brand_app", "Files") &&
                   ui_visible("app_window") &&
                   ui_layer_exists("files_app") &&
                   ui_text_equals("files_path_title", "/apps/yui-shell/assets") &&
                   ui_text_contains("files_count_label", "items") &&
                   ui_text_nonempty("files_row_0_name");
    if (files_ok) {
        tap_layer("files_nav_apps");
        oa_yui_render();
        files_ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps");
    }
    if (files_ok) {
        tap_layer("files_row_0");
        oa_yui_render();
        files_ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps/browser");
    }
    if (files_ok) {
        tap_layer("files_up_btn");
        oa_yui_render();
        files_ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps");
    }
    if (files_ok) {
        tap_layer("files_nav_shell");
        oa_yui_render();
        files_ok = ui_text_equals("files_path_title", "/apps/yui-shell");
    }
    if (files_ok) {
        tap_layer("files_row_3");
        oa_yui_render();
        files_ok = ui_text_equals("files_preview_name", "mocha.json") &&
                   ui_text_nonempty("files_preview_excerpt");
    }
    if (files_ok) {
        files_ok = save_shot("files") == 0;
    }
    if (files_ok) {
        files_ok = close_app_checked() &&
                   !ui_layer_exists("files_app");
    }
    log_value("[yui-shell] app files ok=", files_ok);
    if (!files_ok) {
        log_line("[yui-shell] files test failed\n");
        return 1;
    }

    /* ---------------- Terminal ---------------- */
    tap_layer("dock_terminal");
    oa_yui_render();
    int term_ok = ui_text_equals("brand_app", "Terminal") &&
                  ui_layer_exists("terminal_app") &&
                  ui_text_contains("term_output", "YUI Shell Terminal 0.1.0");
    if (term_ok) {
        tap_layer("term_chip_ls");
        oa_yui_render();
        term_ok = ui_text_contains("term_output", "shell.js");
    }
    if (term_ok) {
        tap_layer("term_chip_uname");
        oa_yui_render();
        term_ok = ui_text_contains("term_output", "aarch64");
    }
    if (term_ok) {
        tap_layer("term_input");
        oa_yui_text_input("echo hello el0");
        tap_layer("term_run_btn");
        oa_yui_render();
        term_ok = ui_text_contains("term_output", "hello el0") &&
                  ui_text_contains("term_side_cmd", "echo hello el0");
    }
    if (term_ok) {
        term_ok = save_shot("terminal") == 0;
    }
    if (term_ok) {
        term_ok = close_app_checked() && !ui_layer_exists("terminal_app");
    }
    log_value("[yui-shell] app terminal ok=", term_ok);
    if (!term_ok) {
        log_line("[yui-shell] terminal test failed\n");
        return 1;
    }

    /* ---------------- Editor ---------------- */
    tap_layer("dock_editor");
    oa_yui_render();
    int editor_ok = ui_text_equals("brand_app", "Editor") &&
                    ui_layer_exists("editor_app") &&
                    ui_text_contains("editor_text", "\"name\"") &&
                    ui_text_contains("editor_stats", "lines");
    if (editor_ok) {
        tap_layer("editor_sample_btn");
        oa_yui_render();
        editor_ok = ui_text_equals("editor_file_label", "package.json") &&
                    ui_text_contains("editor_text", "yui-demo");
    }
    if (editor_ok) {
        tap_layer("editor_format_btn");
        oa_yui_render();
        editor_ok = ui_text_contains("editor_note", "Formatted");
    }
    if (editor_ok) {
        editor_ok = save_shot("editor") == 0;
    }
    if (editor_ok) {
        char before_stats[160];
        ui_text_copy("editor_stats", before_stats, sizeof(before_stats));
        tap_layer("editor_text");
        oa_yui_text_input("x");
        oa_yui_render();
        char after_stats[160];
        ui_text_copy("editor_stats", after_stats, sizeof(after_stats));
        editor_ok = strcmp(before_stats, after_stats) != 0 &&
                    ui_text_contains("editor_text", "x");
    }
    if (editor_ok) {
        editor_ok = close_app_checked() && !ui_layer_exists("editor_app");
    }
    log_value("[yui-shell] app editor ok=", editor_ok);
    if (!editor_ok) {
        log_line("[yui-shell] editor test failed\n");
        return 1;
    }

    /* ---------------- Browser ---------------- */
    tap_layer("dock_browser");
    oa_yui_render();
    int browser_ok = ui_text_equals("brand_app", "Browser") &&
                     ui_layer_exists("browser_app") &&
                     ui_visible("browser_home_view") &&
                     ui_text_equals("browser_url", "yui://home");
    if (browser_ok) {
        tap_layer("browser_card_0");
        oa_yui_render();
        browser_ok = ui_visible("browser_article_view") &&
                     ui_text_equals("browser_page_title", "YUI Runtime");
    }
    if (browser_ok) {
        tap_layer("browser_back_btn");
        oa_yui_render();
        browser_ok = ui_visible("browser_home_view");
    }
    if (browser_ok) {
        tap_layer("browser_card_1");
        oa_yui_render();
        browser_ok = ui_text_equals("browser_page_title", "Component Library");
    }
    if (browser_ok) {
        tap_layer("browser_home_btn");
        oa_yui_render();
        tap_layer("browser_card_0");
        oa_yui_render();
        browser_ok = ui_text_equals("browser_page_title", "YUI Runtime");
    }
    if (browser_ok) {
        browser_ok = save_shot("browser") == 0;
    }
    if (browser_ok) {
        browser_ok = close_app_checked() && !ui_layer_exists("browser_app");
    }
    log_value("[yui-shell] app browser ok=", browser_ok);
    if (!browser_ok) {
        log_line("[yui-shell] browser test failed\n");
        return 1;
    }

    /* ---------------- Music ---------------- */
    tap_layer("dock_music");
    oa_yui_render();
    int music_ok = ui_text_equals("brand_app", "Music") &&
                   ui_layer_exists("music_app") &&
                   ui_text_equals("music_title", "Midnight Glass") &&
                   ui_text_equals("music_state_label", "Paused") &&
                   ui_text_equals("music_play_btn", "Play");
    if (music_ok) {
        tap_layer("music_play_btn");
        oa_yui_render();
        music_ok = ui_text_equals("music_state_label", "Playing") &&
                   ui_text_equals("music_play_btn", "Pause");
    }
    if (music_ok) {
        tap_layer("music_next_btn");
        oa_yui_render();
        music_ok = ui_text_equals("music_title", "EL0 Pulse");
    }
    if (music_ok) {
        tap_layer("music_track_2");
        oa_yui_render();
        music_ok = ui_text_equals("music_title", "Microkernel Dreams") &&
                   ui_text_equals("music_main_title", "Microkernel Dreams");
    }
    if (music_ok) {
        tap_layer("music_vol_down");
        oa_yui_render();
        music_ok = ui_text_equals("music_volume_label", "60%") &&
                   ui_text_equals("quick_value_volume", "60%");
    }
    if (music_ok) {
        music_ok = save_shot("music") == 0;
    }
    if (music_ok) {
        music_ok = close_app_checked() && !ui_layer_exists("music_app");
    }
    log_value("[yui-shell] app music ok=", music_ok);
    if (!music_ok) {
        log_line("[yui-shell] music test failed\n");
        return 1;
    }

    /* ---------------- Gallery ---------------- */
    tap_layer("dock_gallery");
    oa_yui_render();
    int gallery_ok = ui_text_equals("brand_app", "Gallery") &&
                     ui_layer_exists("gallery_app") &&
                     ui_text_equals("gallery_preview_title", "Aurora Fields");
    if (gallery_ok) {
        tap_layer("gallery_next_btn");
        oa_yui_render();
        gallery_ok = ui_text_equals("gallery_preview_title", "Copper Dunes");
    }
    if (gallery_ok) {
        tap_layer("gallery_tile_4");
        oa_yui_render();
        gallery_ok = ui_text_equals("gallery_preview_title", "Violet Ridge");
    }
    if (gallery_ok) {
        tap_layer("gallery_fav_btn");
        oa_yui_render();
        gallery_ok = ui_text_equals("gallery_fav_btn", "Favorited");
    }
    if (gallery_ok) {
        gallery_ok = save_shot("gallery") == 0;
    }
    if (gallery_ok) {
        gallery_ok = close_app_checked() && !ui_layer_exists("gallery_app");
    }
    log_value("[yui-shell] app gallery ok=", gallery_ok);
    if (!gallery_ok) {
        log_line("[yui-shell] gallery test failed\n");
        return 1;
    }

    /* ---------------- Settings ---------------- */
    tap_layer("dock_settings");
    oa_yui_render();
    int settings_ok = ui_text_equals("brand_app", "Settings") &&
                      ui_layer_exists("settings_app") &&
                      ui_text_equals("settings_vol_value", "60%") &&
                      ui_text_contains("settings_wifi_state", "Connected");
    if (settings_ok) {
        tap_layer("settings_wifi_btn");
        oa_yui_render();
        settings_ok = ui_text_equals("settings_wifi_state", "Off") &&
                      ui_text_equals("quick_value_wifi", "Off");
    }
    if (settings_ok) {
        tap_layer("settings_wifi_btn");
        tap_layer("settings_vol_up");
        oa_yui_render();
        settings_ok = ui_text_equals("settings_vol_value", "70%") &&
                      ui_text_equals("quick_value_volume", "70%");
    }
    if (settings_ok) {
        tap_layer("settings_bright_down");
        oa_yui_render();
        settings_ok = ui_text_equals("settings_bright_value", "70%");
    }
    if (settings_ok) {
        tap_layer("settings_reset_btn");
        oa_yui_render();
        settings_ok = ui_text_equals("settings_vol_value", "70%") &&
                      ui_text_equals("settings_bright_value", "80%") &&
                      ui_text_equals("settings_status", "Defaults restored");
    }
    if (settings_ok) {
        settings_ok = save_shot("settings") == 0;
    }
    if (settings_ok) {
        settings_ok = close_app_checked() && !ui_layer_exists("settings_app");
    }
    log_value("[yui-shell] app settings ok=", settings_ok);
    if (!settings_ok) {
        log_line("[yui-shell] settings test failed\n");
        return 1;
    }

    /* ---------------- App Store + installed Calculator ---------------- */
    tap_layer("dock_store");
    oa_yui_render();
    int store_ok = ui_text_equals("brand_app", "App Store") &&
                   ui_layer_exists("store_app") &&
                   ui_text_contains("store_summary", "2 packages") &&
                   ui_text_equals("store_pkg_0_title", "Calculator") &&
                   ui_text_equals("store_pkg_0_btn", "Install") &&
                   ui_text_nonempty("store_pkg_0_icon");
    if (store_ok) {
        tap_layer("store_pkg_0_btn");
        oa_yui_render();
        store_ok = ui_text_equals("store_pkg_0_btn", "Open") &&
                   ui_text_contains("store_status", "installed") &&
                   ui_text_equals("store_installed_label", "Installed: 1");
    }
    if (store_ok) {
        tap_layer("store_pkg_1_btn");
        oa_yui_render();
        store_ok = ui_text_equals("store_pkg_1_btn", "Open") &&
                   ui_text_contains("store_status", "installed") &&
                   ui_text_equals("store_installed_label", "Installed: 2");
    }
    if (store_ok) {
        store_ok = save_shot("store") == 0;
    }
    if (store_ok) {
        tap_layer("store_pkg_0_btn");
        oa_yui_render();
        store_ok = ui_layer_exists("calc_app") &&
                   !ui_layer_exists("store_app") &&
                   ui_text_equals("brand_app", "Calculator") &&
                   ui_text_equals("calc_display", "0");
    }
    if (store_ok) {
        tap_layer("calc_key_4");
        tap_layer("calc_key_15");
        tap_layer("calc_key_5");
        tap_layer("calc_key_18");
        oa_yui_render();
        store_ok = ui_text_equals("calc_display", "15") &&
                   ui_text_contains("calc_expr", "15");
    }
    if (store_ok) {
        store_ok = save_shot("calculator") == 0;
    }
    if (store_ok) {
        store_ok = close_app_checked() && !ui_layer_exists("calc_app");
    }
    log_value("[yui-shell] app store ok=", store_ok);
    if (!store_ok) {
        log_line("[yui-shell] store test failed\n");
        return 1;
    }

    log_value("[yui-shell] apps ok=", 1);

    /* JS tray click toggles the quick settings panel. */
    Layer *panel = oa_yui_find_layer("quick_panel");
    tap_layer("tray_wifi");
    oa_yui_render();
    int panel_open = panel && panel->visible == VISIBLE;
    log_value("[yui-shell] tray panel open=", panel_open);
    if (!panel_open) {
        log_line("[yui-shell] tray panel failed\n");
        return 1;
    }
    rc = save_shot("panel");
    log_value("[yui-shell] panel screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] panel screenshot failed\n");
        return 1;
    }
    tap_layer("tray_wifi");
    oa_yui_render();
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
    log_value("[yui-shell] elapsed ms=", (long)backend_get_ticks());
    log_line("[yui-shell] done\n");
    oa_sleep_ms(50);
    oa_poweroff();
    oa_sleep_ms(50);
    return 0;
}
