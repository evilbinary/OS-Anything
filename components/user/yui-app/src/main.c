/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-24
 *
 * Generic YUI application window host.  The desktop shell or Store forks
 * and execve()s this image with:
 *   argv[1] = app.json path (e.g. /apps/yui-shell/apps/files/app.json)
 *   argv[2] = window title
 *   argv[3] = x, argv[4] = y
 *   argv[5] = optional self-test/screenshot name (empty => interactive)
 *
 * It calls xclient directly: one shared-memory xserver window per process,
 * while YUI renders into that window framebuffer through its memory backend.
 */

#include "libuser.h"
#include "yui_port.h"
#include "xclient.h"
#include "layer.h"
#include "focus.h"
#include "js_module.h"

#include <string.h>

#define APP_W 1200
#define APP_H 508

/* Window frame/title-bar palette matching the Catppuccin Mocha YUI theme. */
static const xclient_window_chrome_t g_window_chrome = {
    .title_top_focus = 0xff1e1e2eU,
    .title_bottom_focus = 0xff181825U,
    .title_top_idle = 0xff181825U,
    .title_bottom_idle = 0xff11111bU,
    .border_focus = 0xff585b70U,
    .border_idle = 0xff313244U,
    .text_focus = 0xffcdd6f4U,
    .text_idle = 0xff7f849cU,
    .button_min = 0xfff9e2afU,
    .button_max = 0xffa6e3a1U,
    .button_close = 0xfff38ba8U,
    .button_idle = 0xff585b70U,
    .glyph = 0xff11111bU,
    .shadow = 0xff05080dU,
};

static xclient_window_t g_win;
static unsigned int g_fb_w;
static unsigned int g_fb_h;
static unsigned int *g_fb;
static int g_test_mode;
static int g_dirty;
static int g_win_x;
static int g_win_y;
static const char *g_app_json_path;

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
    if (text) {
        log_write_all(text, (unsigned long)strlen(text));
    }
}

static void log_value(const char *prefix, long value) {
    char buf[192];
    int n = oa_snprintf(buf, sizeof(buf), "%s%ld\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static int parse_int(const char *s) {
    int sign = 1;
    int v = 0;
    if (!s) {
        return 0;
    }
    if (*s == '-') {
        sign = -1;
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return sign * v;
}

static void app_present(void) {
    if (g_win != 0) {
        __asm__ volatile("dsb sy" ::: "memory");
        (void)xclient_window_present(g_win);
    }
}

static int app_spawn(const char *json_path, const char *title, int x, int y,
                     const char *test_name) {
    long pid = oa_fork();
    if (pid < 0) {
        log_value("[yui-app] fork failed=", pid);
        return (int)pid;
    }
    if (pid == 0) {
        char xbuf[16];
        char ybuf[16];
        oa_snprintf(xbuf, sizeof(xbuf), "%d", x);
        oa_snprintf(ybuf, sizeof(ybuf), "%d", y);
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
        int n = oa_snprintf(line, sizeof(line), "[yui-app] execve failed=%ld\n", rc);
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
        oa_exit(127);
    }
    return (int)pid;
}

/* ---------------- optional self-test helpers (JSON+JS apps) -------------- */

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

static int ui_visible(const char *id) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->visible == VISIBLE;
}

static int save_shot(const char *name) {
    char path[128];
    char prefix[128];
    oa_snprintf(path, sizeof(path), "/ext2/yui-shell-%s.png", name);
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    app_present();
    int rc = oa_yui_screenshot_png(path);
    oa_snprintf(prefix, sizeof(prefix), "[yui-app] shot %s rc=", name);
    log_value(prefix, rc);
    return rc;
}

static int test_files(void) {
    int ok = ui_text_equals("files_path_title", "/apps/yui-shell/assets") &&
             ui_text_contains("files_count_label", "items") &&
             ui_text_nonempty("files_row_0_name");
    if (ok) {
        tap_layer("files_nav_apps");
        ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps");
    }
    if (ok) {
        tap_layer("files_row_0");
        ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps/browser");
    }
    if (ok) {
        tap_layer("files_up_btn");
        ok = ui_text_equals("files_path_title", "/apps/yui-shell/apps");
    }
    if (ok) {
        tap_layer("files_nav_shell");
        ok = ui_text_equals("files_path_title", "/apps/yui-shell");
    }
    if (ok) {
        tap_layer("files_row_3");
        ok = ui_text_equals("files_preview_name", "mocha.json") &&
             ui_text_nonempty("files_preview_excerpt");
    }
    if (ok) {
        ok = save_shot("files") == 0;
    }
    if (ok) {
        unsigned long accent = oa_yui_count_color(0x89b4faU);
        log_value("[yui-shell] accent pixels=", (long)accent);
        if (accent < 4) {
            log_line("[yui-shell] pixels failed\n");
            ok = 0;
        } else {
            log_line("[yui-shell] pixels ok\n");
        }
    }
    return ok;
}

static int test_terminal(void) {
    int ok = ui_text_contains("term_output", "YUI Shell Terminal 0.1.0");
    if (ok) {
        tap_layer("term_chip_ls");
        ok = ui_text_contains("term_output", "shell.js");
    }
    if (ok) {
        tap_layer("term_chip_uname");
        ok = ui_text_contains("term_output", "aarch64");
    }
    if (ok) {
        tap_layer("term_input");
        oa_yui_text_input("echo hello el0");
        tap_layer("term_run_btn");
        ok = ui_text_contains("term_output", "hello el0") &&
             ui_text_contains("term_side_cmd", "echo hello el0");
    }
    if (ok) {
        ok = save_shot("terminal") == 0;
    }
    return ok;
}

static int test_editor(void) {
    int ok = ui_text_contains("editor_text", "\"name\"") &&
             ui_text_contains("editor_stats", "lines");
    if (ok) {
        tap_layer("editor_sample_btn");
        ok = ui_text_equals("editor_file_label", "package.json") &&
             ui_text_contains("editor_text", "yui-demo");
    }
    if (ok) {
        tap_layer("editor_format_btn");
        ok = ui_text_contains("editor_note", "Formatted");
    }
    if (ok) {
        ok = save_shot("editor") == 0;
    }
    if (ok) {
        Layer *l = oa_yui_find_layer("editor_stats");
        char before[160];
        char after[160];
        before[0] = 0;
        after[0] = 0;
        if (l && l->text) {
            strncpy(before, l->text, sizeof(before) - 1);
            before[sizeof(before) - 1] = 0;
        }
        tap_layer("editor_text");
        oa_yui_text_input("x");
        l = oa_yui_find_layer("editor_stats");
        if (l && l->text) {
            strncpy(after, l->text, sizeof(after) - 1);
            after[sizeof(after) - 1] = 0;
        }
        ok = strcmp(before, after) != 0 &&
             ui_text_contains("editor_text", "x");
    }
    return ok;
}

static int test_browser(void) {
    int ok = ui_visible("browser_home_view") &&
             ui_text_equals("browser_url", "yui://home");
    if (ok) {
        tap_layer("browser_card_0");
        ok = ui_visible("browser_article_view") &&
             ui_text_equals("browser_page_title", "YUI Runtime");
    }
    if (ok) {
        tap_layer("browser_back_btn");
        ok = ui_visible("browser_home_view");
    }
    if (ok) {
        tap_layer("browser_card_1");
        ok = ui_text_equals("browser_page_title", "Component Library");
    }
    if (ok) {
        tap_layer("browser_home_btn");
        tap_layer("browser_card_0");
        ok = ui_text_equals("browser_page_title", "YUI Runtime");
    }
    if (ok) {
        ok = save_shot("browser") == 0;
    }
    return ok;
}

static int test_music(void) {
    int ok = ui_text_equals("music_title", "Midnight Glass") &&
             ui_text_equals("music_state_label", "Paused") &&
             ui_text_equals("music_play_btn", "Play");
    if (ok) {
        tap_layer("music_play_btn");
        ok = ui_text_equals("music_state_label", "Playing") &&
             ui_text_equals("music_play_btn", "Pause");
    }
    if (ok) {
        tap_layer("music_next_btn");
        ok = ui_text_equals("music_title", "EL0 Pulse");
    }
    if (ok) {
        tap_layer("music_track_2");
        ok = ui_text_equals("music_title", "Microkernel Dreams") &&
             ui_text_equals("music_main_title", "Microkernel Dreams");
    }
    if (ok) {
        tap_layer("music_vol_down");
        ok = ui_text_equals("music_volume_label", "60%");
    }
    if (ok) {
        ok = save_shot("music") == 0;
    }
    return ok;
}

static int test_gallery(void) {
    int ok = ui_text_equals("gallery_preview_title", "Aurora Fields");
    if (ok) {
        tap_layer("gallery_next_btn");
        ok = ui_text_equals("gallery_preview_title", "Copper Dunes");
    }
    if (ok) {
        tap_layer("gallery_tile_4");
        ok = ui_text_equals("gallery_preview_title", "Violet Ridge");
    }
    if (ok) {
        tap_layer("gallery_fav_btn");
        ok = ui_text_equals("gallery_fav_btn", "Favorited");
    }
    if (ok) {
        ok = save_shot("gallery") == 0;
    }
    return ok;
}

static int test_settings(void) {
    int ok = ui_text_equals("settings_vol_value", "70%") &&
             ui_text_contains("settings_wifi_state", "Connected");
    if (ok) {
        tap_layer("settings_wifi_btn");
        ok = ui_text_equals("settings_wifi_state", "Off");
    }
    if (ok) {
        tap_layer("settings_wifi_btn");
        tap_layer("settings_vol_up");
        ok = ui_text_equals("settings_vol_value", "80%");
    }
    if (ok) {
        tap_layer("settings_bright_down");
        ok = ui_text_equals("settings_bright_value", "70%");
    }
    if (ok) {
        tap_layer("settings_reset_btn");
        ok = ui_text_equals("settings_vol_value", "70%") &&
             ui_text_equals("settings_bright_value", "80%") &&
             ui_text_equals("settings_status", "Defaults restored");
    }
    if (ok) {
        ok = save_shot("settings") == 0;
    }
    return ok;
}

static const char *pkg_json(int idx) {
    if (idx == 0) {
        return "/apps/yui-shell/store/packages/calculator/app.json";
    }
    return "/apps/yui-shell/store/packages/notes/app.json";
}

static const char *pkg_title(int idx) {
    return idx == 0 ? "Calculator" : "Notes";
}

static int test_calculator(void) {
    int ok = ui_text_equals("calc_display", "0");
    if (ok) {
        tap_layer("calc_key_4");
        tap_layer("calc_key_15");
        tap_layer("calc_key_5");
        tap_layer("calc_key_18");
        ok = ui_text_equals("calc_display", "15") &&
             ui_text_contains("calc_expr", "15");
    }
    if (ok) {
        ok = save_shot("calculator") == 0;
    }
    log_value("[yui-shell] app calculator ok=", ok);
    return ok;
}

static int test_store(void) {
    int ok = ui_text_contains("store_summary", "2 packages") &&
             ui_text_equals("store_pkg_0_title", "Calculator") &&
             ui_text_equals("store_pkg_0_btn", "Install") &&
             ui_text_nonempty("store_pkg_0_icon");
    if (ok) {
        tap_layer("store_pkg_0_btn");
        ok = ui_text_equals("store_pkg_0_btn", "Open") &&
             ui_text_contains("store_status", "installed") &&
             ui_text_equals("store_installed_label", "Installed: 1");
    }
    if (ok) {
        tap_layer("store_pkg_1_btn");
        ok = ui_text_equals("store_pkg_1_btn", "Open") &&
             ui_text_contains("store_status", "installed") &&
             ui_text_equals("store_installed_label", "Installed: 2");
    }
    if (ok) {
        ok = save_shot("store") == 0;
    }
    if (ok) {
        int pid = app_spawn(pkg_json(0), pkg_title(0), g_win_x + 8,
                            g_win_y + 8, "calculator");
        int status = -1;
        if (pid <= 0 || oa_waitpid(pid, &status, 0) != pid ||
            ((status >> 8) & 0xff) != 0) {
            ok = 0;
        }
    }
    return ok;
}

static int run_self_test(const char *name) {
    int ok = 0;
    if (strcmp(name, "files") == 0) {
        ok = test_files();
        log_value("[yui-shell] app files ok=", ok);
    } else if (strcmp(name, "terminal") == 0) {
        ok = test_terminal();
        log_value("[yui-shell] app terminal ok=", ok);
    } else if (strcmp(name, "editor") == 0) {
        ok = test_editor();
        log_value("[yui-shell] app editor ok=", ok);
    } else if (strcmp(name, "browser") == 0) {
        ok = test_browser();
        log_value("[yui-shell] app browser ok=", ok);
    } else if (strcmp(name, "music") == 0) {
        ok = test_music();
        log_value("[yui-shell] app music ok=", ok);
    } else if (strcmp(name, "gallery") == 0) {
        ok = test_gallery();
        log_value("[yui-shell] app gallery ok=", ok);
    } else if (strcmp(name, "settings") == 0) {
        ok = test_settings();
        log_value("[yui-shell] app settings ok=", ok);
    } else if (strcmp(name, "store") == 0) {
        ok = test_store();
        log_value("[yui-shell] app store ok=", ok);
    } else if (strcmp(name, "calculator") == 0) {
        ok = test_calculator();
    } else {
        log_line("[yui-app] unknown test\n");
        ok = 0;
    }
    return ok ? 0 : 1;
}

/* ---------------- interactive store package launch hooks ----------------- */

static void store_button_click(const char *id, void *user) {
    (void)user;
    Layer *l = oa_yui_find_layer(id);
    if (!l) {
        return;
    }
    int was_open = l->text && strcmp(l->text, "Open") == 0;
    (void)js_module_call_event("storeClick", l);
    g_dirty = 1;
    if (was_open) {
        int idx = (id[10] >= '0' && id[10] <= '9') ? (id[10] - '0') : 0;
        if (idx < 0 || idx > 1) {
            idx = 0;
        }
        (void)app_spawn(pkg_json(idx), pkg_title(idx), g_win_x + 8,
                        g_win_y + 8, "");
    }
}

static int is_store_app(const char *json_path) {
    return json_path && strstr(json_path, "/apps/store/app.json") != NULL;
}

static int marker_exists(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static void marker_create(const char *path) {
    int fd = (int)oa_open(path, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        (void)oa_write(fd, "ok\n", 3);
        oa_close(fd);
    }
}

/* Hold an initial app window for a multi-window desktop screenshot. */
static int run_preview(void) {
    long pid = oa_getpid();
    char ready[64];
    char stop[64];
    oa_snprintf(ready, sizeof(ready), "/ext2/yui-ready-%ld.ok", pid);
    oa_snprintf(stop, sizeof(stop), "/ext2/yui-stop-%ld.ok", pid);
    marker_create(ready);
    log_value("[yui-app] preview ready pid=", pid);
    int elapsed = 0;
    while (elapsed < 15000) {
        if (marker_exists(stop)) {
            break;
        }
        xclient_event_t ev;
        int rc;
        int dirty = 0;
        while ((rc = xclient_poll_event(g_win, &ev)) > 0) {
            if (ev.type == XCLIENT_EVENT_CLOSE) {
                elapsed = 15000;
                break;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                ev.type == XCLIENT_EVENT_MOUSE_UP ||
                ev.type == XCLIENT_EVENT_MOUSE_WHEEL ||
                ev.type == XCLIENT_EVENT_KEY_DOWN ||
                ev.type == XCLIENT_EVENT_KEY_UP) {
                oa_yui_input_event_t iev;
                memset(&iev, 0, sizeof(iev));
                iev.type = ev.type;
                iev.window_id = ev.window_id;
                iev.x = ev.x;
                iev.y = ev.y;
                iev.button = ev.button;
                iev.wheel = ev.wheel;
                iev.keycode = ev.keycode;
                iev.pressed = ev.pressed;
                iev.mods = ev.mods;
                iev.ch = ev.ch;
                (void)oa_yui_dispatch_event(&iev);
                dirty = 1;
            }
        }
        if (dirty) {
            oa_yui_render();
            app_present();
        }
        oa_sleep_ms(20);
        elapsed += 20;
    }
    oa_unlink(ready);
    oa_unlink(stop);
    return 0;
}

static int run_interactive(void) {
    if (is_store_app(g_app_json_path)) {
        (void)oa_yui_on_click("store_pkg_0_btn", store_button_click, NULL);
        (void)oa_yui_on_click("store_pkg_1_btn", store_button_click, NULL);
    }
    oa_yui_render();
    app_present();
    for (;;) {
        xclient_event_t ev;
        int rc;
        g_dirty = 0;
        while ((rc = xclient_poll_event(g_win, &ev)) > 0) {
            if (ev.type == XCLIENT_EVENT_CLOSE) {
                return 0;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                ev.type == XCLIENT_EVENT_MOUSE_UP ||
                ev.type == XCLIENT_EVENT_MOUSE_WHEEL ||
                ev.type == XCLIENT_EVENT_KEY_DOWN ||
                ev.type == XCLIENT_EVENT_KEY_UP) {
                oa_yui_input_event_t iev;
                memset(&iev, 0, sizeof(iev));
                iev.type = ev.type;
                iev.window_id = ev.window_id;
                iev.x = ev.x;
                iev.y = ev.y;
                iev.button = ev.button;
                iev.wheel = ev.wheel;
                iev.keycode = ev.keycode;
                iev.pressed = ev.pressed;
                iev.mods = ev.mods;
                iev.ch = ev.ch;
                (void)oa_yui_dispatch_event(&iev);
                g_dirty = 1;
            }
        }
        if (g_dirty) {
            oa_yui_render();
            app_present();
        }
        oa_sleep_ms(15);
    }
}

int main(int argc, char **argv) {
    const char *json_path = (argc > 1 && argv[1]) ? argv[1] : "";
    const char *title = (argc > 2 && argv[2] && argv[2][0]) ? argv[2] : "YUI App";
    int x = (argc > 3 && argv[3]) ? parse_int(argv[3]) : 40;
    int y = (argc > 4 && argv[4]) ? parse_int(argv[4]) : 54;
    const char *test_name = (argc > 5 && argv[5]) ? argv[5] : "";
    g_test_mode = test_name[0] != 0;
    g_app_json_path = json_path;
    g_win_x = x;
    g_win_y = y;

    if (!json_path[0]) {
        log_line("[yui-app] missing app json path\n");
        return 1;
    }
    log_line("[yui-app] start ");
    log_line(json_path);
    log_line("\n");

    int rc = -1;
    for (int attempt = 0; attempt < 150; attempt++) {
        if (xclient_connect() == 0) {
            g_win = xclient_window_create(x, y, APP_W, APP_H, title);
        }
        if (g_win != 0) {
            break;
        }
        oa_sleep_ms(20);
    }
    if (g_win == 0) {
        log_line("[yui-app] window create failed\n");
        return 1;
    }
    if (xclient_window_set_chrome(g_win, &g_window_chrome) != 0) {
        log_line("[yui-app] chrome theme failed\n");
        (void)xclient_window_destroy(g_win);
        return 1;
    }
    g_fb = (unsigned int *)xclient_window_framebuffer(g_win);
    g_fb_w = xclient_window_width(g_win);
    g_fb_h = xclient_window_height(g_win);
    if (!g_fb || g_fb_w == 0 || g_fb_h == 0) {
        log_line("[yui-app] framebuffer failed\n");
        (void)xclient_window_destroy(g_win);
        return 1;
    }
    log_value("[yui-app] window id=", (long)g_win);
    log_value("[yui-app] size w=", (long)g_fb_w);
    log_value("[yui-app] size h=", (long)g_fb_h);

    unsigned long fb_bytes = (unsigned long)g_fb_w * g_fb_h * 4UL;
    rc = oa_yui_init_file_backend(json_path, OA_YUI_BACKEND_MEMORY,
                                  (int)g_fb_w, (int)g_fb_h, g_fb, fb_bytes,
                                  NULL, NULL);
    if (rc != 0) {
        log_value("[yui-app] yui init failed=", rc);
        (void)xclient_window_destroy(g_win);
        return 1;
    }
    log_line("[yui-app] yui ready\n");
    oa_yui_render();
    app_present();

    int result;
    if (strcmp(test_name, "preview") == 0) {
        result = run_preview();
    } else if (g_test_mode) {
        result = run_self_test(test_name);
    } else {
        result = run_interactive();
    }
    oa_yui_shutdown();
    (void)xclient_window_destroy(g_win);
    log_line("[yui-app] exit\n");
    return result;
}
