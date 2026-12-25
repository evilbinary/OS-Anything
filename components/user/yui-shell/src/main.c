/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * YUI Shell desktop app.  Runs as a fullscreen borderless xclient window
 * (wallpaper, menubar, dock, quick panel).  Dock clicks fork/exec the
 * generic /bin/yui-app host; each app creates its own xclient window so
 * xserver composites real multi-process windows.
 */

#include "libuser.h"
#include "yui_port.h"
#include "xclient.h"

#include "backend.h"
#include "focus.h"
#include "js_module.h"
#include "layer.h"
#include "layer_update.h"

#include <string.h>

#define UI_W 1280
#define UI_H 720
#define YUI_OUT_DIR "/ext2/uhome"
#define YUI_CONFIG_PATH "/users/1000/yui-shell-config.json"

typedef struct {
    const char *dock_id;
    const char *json_path;
    const char *title;
    const char *test_name;
} shell_app_t;

static const shell_app_t g_shell_apps[] = {
    {"dock_files", "/apps/yui-shell/apps/files/app.json", "Files", "files"},
    {"dock_terminal", "/apps/yui-shell/apps/terminal/app.json", "Terminal", "terminal"},
    {"dock_editor", "/apps/yui-shell/apps/editor/app.json", "Editor", "editor"},
    {"dock_browser", "/apps/yui-shell/apps/browser/app.json", "Browser", "browser"},
    {"dock_music", "/apps/yui-shell/apps/music/app.json", "Music", "music"},
    {"dock_gallery", "/apps/yui-shell/apps/gallery/app.json", "Gallery", "gallery"},
    {"dock_store", "/apps/yui-shell/apps/store/app.json", "Store", "store"},
    {"dock_tasks", "/apps/yui-shell/apps/tasks/app.json", "Task Manager", "tasks"},
    {"dock_settings", "/apps/yui-shell/apps/settings/app.json", "Settings", "settings"},
};

static int g_test_mode = 1;
static int g_launch_slot;
static int g_preview_slot;
static long g_last_pid = -1;
static const char *g_override_test_name;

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

static int marker_file_exists(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static void marker_file_create(const char *path) {
    int fd = (int)oa_open(path, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        (void)oa_write(fd, "ok\n", 3);
        oa_close(fd);
    }
}

static int wait_for_marker(const char *path, int timeout_ms) {
    for (int waited = 0; waited < timeout_ms; waited += 20) {
        if (marker_file_exists(path)) {
            return 1;
        }
        oa_sleep_ms(20);
    }
    return 0;
}

static void wait_for_assets(void) {
    for (int i = 0; i < 500; i++) {
        if (file_available("/apps/yui-shell/ui.json") &&
            file_available("/apps/yui-shell/shell.js") &&
            file_available("/apps/yui-shell/registry.js") &&
            file_available("/bin/yui-app")) {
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

static int save_shot(const char *name) {
    char path[128];
    char prefix[128];
    oa_snprintf(path, sizeof(path), YUI_OUT_DIR "/yui-shell-%s.png", name);
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    int rc = oa_yui_screenshot_png(path);
    oa_snprintf(prefix, sizeof(prefix), "[yui-shell] shot %s rc=", name);
    log_value(prefix, rc);
    return rc;
}

static long spawn_app_process(const char *json_path, const char *title,
                              const char *test_name) {
    int x;
    int y;
    if (test_name && strcmp(test_name, "preview") == 0) {
        int slot = g_preview_slot++ % 2;
        x = slot ? 48 : 24;
        y = slot ? 132 : 30;
    } else {
        int slot = g_launch_slot++ % 3;
        x = 40 + slot * 18;
        y = 54 + slot * 18;
    }
    char xbuf[16];
    char ybuf[16];
    oa_snprintf(xbuf, sizeof(xbuf), "%d", x);
    oa_snprintf(ybuf, sizeof(ybuf), "%d", y);
    long pid = oa_fork();
    if (pid < 0) {
        log_value("[yui-shell] fork failed=", pid);
        return pid;
    }
    if (pid == 0) {
        char *argv[7];
        argv[0] = "yui-app";
        argv[1] = (char *)json_path;
        argv[2] = (char *)title;
        argv[3] = xbuf;
        argv[4] = ybuf;
        argv[5] = (char *)(test_name ? test_name : "");
        argv[6] = 0;
        char *envp[1] = {0};
        long rc = oa_execve("/bin/yui-app", argv, envp);
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[yui-shell] execve failed=%ld\n", rc);
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
        oa_exit(127);
    }
    log_value("[yui-shell] launch ", pid);
    return pid;
}

static int wait_child_ok(long pid) {
    if (pid <= 0) {
        return 0;
    }
    int status = -1;
    long rc = oa_waitpid((int)pid, &status, 0);
    return rc == pid && (((status >> 8) & 0xff) == 0);
}

static const shell_app_t *app_for_dock(const char *id) {
    if (!id) {
        return 0;
    }
    for (unsigned long i = 0;
         i < sizeof(g_shell_apps) / sizeof(g_shell_apps[0]); i++) {
        if (strcmp(g_shell_apps[i].dock_id, id) == 0) {
            return &g_shell_apps[i];
        }
    }
    return 0;
}

static void shell_dock_click(const char *id, void *user) {
    (void)user;
    const shell_app_t *app = app_for_dock(id);
    if (!app) {
        return;
    }
    const char *mode = g_override_test_name
                           ? g_override_test_name
                           : (g_test_mode ? app->test_name : "");
    g_last_pid = spawn_app_process(app->json_path, app->title, mode);
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        (void)js_module_call_event("shellDockClick", layer);
    }
}

static void save_theme_config(const char *mode) {
    if (!mode || !mode[0]) {
        return;
    }
    char buf[64];
    int n = oa_snprintf(buf, sizeof(buf), "{\"themeMode\":\"%s\"}\n",
                        mode);
    if (n <= 0) {
        return;
    }
    int fd = (int)oa_open("/apps/yui-shell/config.json",
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd < 0) {
        fd = (int)oa_open(YUI_CONFIG_PATH,
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    }
    if (fd >= 0) {
        (void)oa_write(fd, buf, (unsigned long)n);
        oa_close(fd);
    }
}

static void shell_theme_click(const char *id, void *user) {
    (void)user;
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        (void)js_module_call_event("shellThemeClick", layer);
    }
    const char *mode = oa_yui_theme_name();
    if (mode && mode[0]) {
        save_theme_config(mode);
    }
}

int main(void) {
    static const char *required_ids[] = {
        "wallpaper", "menubar", "brand_app", "tray_time",
        "tray_wifi", "tray_volume", "tray_battery", "tray_bluetooth",
        "tray_battery_text", "dock",
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_store", "dock_tasks", "dock_settings",
        "quick_panel",
        "dock_active_bg", "dock_dot_0", "dock_dot_1", "dock_dot_2",
        "dock_dot_3", "dock_dot_4", "dock_dot_5", "dock_dot_6",
        "dock_dot_7", "dock_dot_8",
        "app_window", "app_outlet", "win_badge", "win_badge_text",
        "win_title", "win_subtitle", "win_close",
        "win_dot_r", "win_dot_y", "win_dot_g", "win_divider"
    };

    log_line("[yui-shell] start\n");
    log_value("[yui-shell] uid=", oa_getuid());
    int canary_fd = (int)oa_open("/system/rootkey", OA_O_RDONLY, 0);
    int system_deny = canary_fd < 0;
    if (canary_fd >= 0) {
        oa_close(canary_fd);
    }
    log_value("[yui-shell] system_deny=", system_deny);
    wait_for_assets();

    int ui_w = UI_W;
    int ui_h = UI_H;
    (void)oa_yui_read_json_size("/apps/yui-shell/ui.json", &ui_w, &ui_h);

    char theme_mode[16];
    if (oa_yui_read_theme_mode("/apps/yui-shell/config.json", theme_mode,
                               sizeof(theme_mode)) != 0) {
        strcpy(theme_mode, "dark");
    }
    char theme_path[128];
    oa_snprintf(theme_path, sizeof(theme_path),
                "/apps/yui-shell/themes/%s.json", theme_mode);
    int rc = oa_yui_load_theme(theme_path);
    if (rc != 0) {
        strcpy(theme_mode, "dark");
        rc = oa_yui_load_theme("/apps/yui-shell/themes/dark.json");
    }
    log_value("[yui-shell] theme load rc=", rc);
    if (rc == 0) {
        rc = oa_yui_set_theme(theme_mode);
        log_value("[yui-shell] theme set rc=", rc);
    }

    rc = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        rc = oa_yui_init_file_backend("/apps/yui-shell/ui.json",
                                      OA_YUI_BACKEND_XCLIENT, ui_w, ui_h,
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
    rc = oa_yui_set_fullscreen(1);
    log_value("[yui-shell] fullscreen rc=", rc);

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

    for (unsigned long i = 0;
         i < sizeof(g_shell_apps) / sizeof(g_shell_apps[0]); i++) {
        (void)oa_yui_on_click(g_shell_apps[i].dock_id, shell_dock_click, NULL);
    }
    (void)oa_yui_on_click("shell_theme_btn", shell_theme_click, NULL);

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
    if (tw <= 0 || th <= 0 || wallpaper->rect.w != ui_w ||
        wallpaper->rect.h != ui_h) {
        log_line("[yui-shell] wallpaper size mismatch\n");
        return 1;
    }
    log_line("[yui-shell] wallpaper ok\n");

    int js_onload = ui_text_equals("brand_app", "YUI Desktop") &&
                    ui_text_equals("tray_battery_text", "82%");
    log_value("[yui-shell] js onload=", js_onload);
    if (!js_onload) {
        log_line("[yui-shell] js onload failed\n");
        return 1;
    }

    /* Two applications launched together in preview mode: independent
     * yui-app processes hold two real xserver windows at the same time, and
     * xclient maps the scanout framebuffer to capture the composited screen. */
    g_test_mode = 1;
    g_override_test_name = "preview";
    tap_layer("dock_files");
    long pid_files = g_last_pid;
    tap_layer("dock_terminal");
    long pid_term = g_last_pid;
    g_override_test_name = 0;
    char ready_files[64];
    char ready_term[64];
    char stop_files[64];
    char stop_term[64];
    oa_snprintf(ready_files, sizeof(ready_files),
                YUI_OUT_DIR "/yui-ready-%ld.ok", pid_files);
    oa_snprintf(ready_term, sizeof(ready_term),
                YUI_OUT_DIR "/yui-ready-%ld.ok", pid_term);
    oa_snprintf(stop_files, sizeof(stop_files),
                YUI_OUT_DIR "/yui-stop-%ld.ok", pid_files);
    oa_snprintf(stop_term, sizeof(stop_term),
                YUI_OUT_DIR "/yui-stop-%ld.ok", pid_term);
    int preview_ready = pid_files > 0 && pid_term > 0 &&
                        pid_files != pid_term &&
                        wait_for_marker(ready_files, 15000) &&
                        wait_for_marker(ready_term, 15000);
    int shot_rc = -1;
    if (preview_ready) {
        oa_sleep_ms(120);
        shot_rc = xclient_screen_screenshot(YUI_OUT_DIR "/yui-shell-multi.png");
        log_value("[yui-shell] multi-window screenshot rc=", shot_rc);
    }
    marker_file_create(stop_files);
    marker_file_create(stop_term);
    int files_done = wait_child_ok(pid_files);
    int term_done = wait_child_ok(pid_term);
    (void)oa_unlink(ready_files);
    (void)oa_unlink(ready_term);
    (void)oa_unlink(stop_files);
    (void)oa_unlink(stop_term);
    int multi_ok = preview_ready && shot_rc == 0 &&
                   files_done && term_done;
    log_value("[yui-shell] multi-window ok=", multi_ok);
    if (!multi_ok) {
        log_line("[yui-shell] multi-window failed\n");
        return 1;
    }

    static const char *dock_sequence[] = {
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_store", "dock_tasks", "dock_settings"
    };
    int apps_ok = 1;
    for (unsigned long i = 0;
         i < sizeof(dock_sequence) / sizeof(dock_sequence[0]); i++) {
        tap_layer(dock_sequence[i]);
        long pid = g_last_pid;
        if (pid <= 0 || !wait_child_ok(pid)) {
            apps_ok = 0;
            log_value("[yui-shell] app launch failed pid=", pid);
        }
    }
    log_value("[yui-shell] apps ok=", apps_ok);
    if (!apps_ok) {
        log_line("[yui-shell] apps failed\n");
        return 1;
    }

    /* Restore the desktop chrome after the app launches. */
    Layer *root2 = oa_yui_root();
    if (root2) {
        (void)js_module_call_event("shellOnLoad", root2);
    }
    oa_yui_render();

    /* JS tray click toggles the quick settings panel. */
    Layer *panel = oa_yui_find_layer("quick_panel");
    tap_layer("tray_wifi");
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
    tap_layer("shell_theme_btn");
    int theme_ok = ui_text_equals("shell_theme_btn", "Theme: Light");
    if (theme_ok) {
        rc = save_shot("panel-light");
        theme_ok = rc == 0;
    }
    tap_layer("shell_theme_btn");
    theme_ok = theme_ok && ui_text_equals("shell_theme_btn", "Theme: Dark");
    log_value("[yui-shell] theme switch ok=", theme_ok);
    if (!theme_ok) {
        log_line("[yui-shell] theme switch failed\n");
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
    rc = oa_yui_screenshot_png(YUI_OUT_DIR "/yui-shell.png");
    log_value("[yui-shell] screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] screenshot failed\n");
        return 1;
    }

    oa_yui_shutdown();
    log_value("[yui-shell] elapsed ms=", (long)backend_get_ticks());
    log_line("[yui-shell] done\n");
    oa_sleep_ms(50);
    oa_poweroff();
    oa_sleep_ms(50);
    return 0;
}
