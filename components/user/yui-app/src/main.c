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

#include <math.h>
#include <string.h>

#define APP_W 1200
#define APP_H 508
#define WIN_HEADER_H 36
#define WIN_RADIUS 16
#define HEADER_FONT "/apps/yui-shell/assets/Roboto-Bold.ttf"
#define HEADER_FONT_SIZE 14
#define HEADER_BTN_Y 18
#define HEADER_BTN_RADIUS 6.0f
#define YUI_OUT_DIR "/ext2/uhome"

static xclient_window_t g_win;
static unsigned int g_fb_w;
static unsigned int g_fb_h;
static unsigned int *g_fb;
static int g_app_w = APP_W;
static int g_app_h = APP_H;
static int g_win_w = APP_W;
static int g_win_h = APP_H + WIN_HEADER_H;
static int g_test_mode;
static int g_dirty;
static int g_win_x;
static int g_win_y;
static int g_focused = 1;
static int g_maximized;
static int g_drag_active;
static int g_drag_off_x;
static int g_drag_off_y;
static const char *g_window_title = "YUI App";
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

static unsigned int mix_rgb(unsigned int a, unsigned int b, int t) {
    int ar = (int)((a >> 16) & 0xFFU);
    int ag = (int)((a >> 8) & 0xFFU);
    int ab = (int)(a & 0xFFU);
    int br = (int)((b >> 16) & 0xFFU);
    int bg = (int)((b >> 8) & 0xFFU);
    int bb = (int)(b & 0xFFU);
    int r = (ar * (255 - t) + br * t) / 255;
    int g = (ag * (255 - t) + bg * t) / 255;
    int bl = (ab * (255 - t) + bb * t) / 255;
    return ((unsigned int)r << 16) | ((unsigned int)g << 8) |
           (unsigned int)bl;
}

static void fb_set_opaque(int x, int y, unsigned int rgb) {
    if (!g_fb || x < 0 || y < 0 || x >= (int)g_fb_w || y >= (int)g_fb_h) {
        return;
    }
    g_fb[(unsigned long)y * g_fb_w + (unsigned long)x] =
        0xff000000U | (rgb & 0xffffffU);
}

static void fb_blend_rgb(int x, int y, unsigned int rgb, unsigned int alpha) {
    if (!g_fb || x < 0 || y < 0 || x >= (int)g_fb_w || y >= (int)g_fb_h ||
        alpha == 0) {
        return;
    }
    unsigned int *dst = &g_fb[(unsigned long)y * g_fb_w + (unsigned long)x];
    if (alpha >= 255) {
        *dst = 0xff000000U | (rgb & 0xffffffU);
        return;
    }
    unsigned int d = *dst;
    unsigned int inv = 255U - alpha;
    unsigned int r = (((rgb >> 16) & 0xFFU) * alpha +
                      ((d >> 16) & 0xFFU) * inv) / 255U;
    unsigned int g = (((rgb >> 8) & 0xFFU) * alpha +
                      ((d >> 8) & 0xFFU) * inv) / 255U;
    unsigned int b = ((rgb & 0xFFU) * alpha +
                      (d & 0xFFU) * inv) / 255U;
    *dst = 0xff000000U | (r << 16) | (g << 8) | b;
}

static void fb_draw_circle(int cx, int cy, float radius,
                           unsigned int rgb) {
    int x0 = (int)floorf((float)cx - radius) - 1;
    int x1 = (int)ceilf((float)cx + radius) + 1;
    int y0 = (int)floorf((float)cy - radius) - 1;
    int y1 = (int)ceilf((float)cy + radius) + 1;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            /* cx/cy are pixel coordinates; the center sits on that pixel. */
            float dx = (float)(x - cx);
            float dy = (float)(y - cy);
            float dist = sqrtf(dx * dx + dy * dy);
            float cov = radius - dist + 0.5f;
            if (cov <= 0.0f) {
                continue;
            }
            if (cov > 1.0f) {
                cov = 1.0f;
            }
            fb_blend_rgb(x, y, rgb, (unsigned int)(cov * 255.0f + 0.5f));
        }
    }
}

#define CORNER_SS 8
#define CORNER_SAMPLES (CORNER_SS * CORNER_SS)

/* Precomputed per-pixel corner coverage: outer rounded-window shape and
 * the inner edge of the 1px border ring.  8x8 subpixel samples give smooth
 * anti-aliasing on both the outer contour and the inner border edge. */
static unsigned char g_corner_outer[WIN_RADIUS][WIN_RADIUS];
static unsigned char g_corner_inner[WIN_RADIUS][WIN_RADIUS];
static int g_corner_ready;

static void corner_cache_init(void) {
    if (g_corner_ready) {
        return;
    }
    const float radius = (float)WIN_RADIUS;
    const float border_w = 1.0f;
    for (int yy = 0; yy < WIN_RADIUS; yy++) {
        for (int xx = 0; xx < WIN_RADIUS; xx++) {
            unsigned int outer = 0;
            unsigned int inner = 0;
            for (int sy = 0; sy < CORNER_SS; sy++) {
                float ly = (float)yy + ((float)sy + 0.5f) / CORNER_SS;
                float dy = radius - ly;
                for (int sx = 0; sx < CORNER_SS; sx++) {
                    float lx = (float)xx + ((float)sx + 0.5f) / CORNER_SS;
                    float dx = radius - lx;
                    float dist2 = dx * dx + dy * dy;
                    if (dist2 <= radius * radius) {
                        outer++;
                        float ir = radius - border_w;
                        if (lx >= border_w && ly >= border_w &&
                            dist2 <= ir * ir) {
                            inner++;
                        }
                    }
                }
            }
            g_corner_outer[yy][xx] = (unsigned char)outer;
            g_corner_inner[yy][xx] = (unsigned char)inner;
        }
    }
    g_corner_ready = 1;
}

static void draw_corner_mask(int left, int top, unsigned int border) {
    corner_cache_init();
    unsigned int br = (border >> 16) & 0xFFU;
    unsigned int bg = (border >> 8) & 0xFFU;
    unsigned int bb = border & 0xFFU;
    for (int yy = 0; yy < WIN_RADIUS; yy++) {
        for (int xx = 0; xx < WIN_RADIUS; xx++) {
            int px = left ? xx : g_win_w - 1 - xx;
            int py = top ? yy : g_win_h - 1 - yy;
            unsigned long idx = (unsigned long)py * g_fb_w +
                                (unsigned long)px;
            unsigned int outer = g_corner_outer[yy][xx];
            if (outer == 0) {
                g_fb[idx] = 0;
                continue;
            }
            unsigned int inner = g_corner_inner[yy][xx];
            unsigned int edge = outer - inner;
            unsigned int base = g_fb[idx] & 0xffffffU;
            unsigned int r = (((base >> 16) & 0xFFU) * inner + br * edge) /
                             outer;
            unsigned int g = (((base >> 8) & 0xFFU) * inner + bg * edge) /
                             outer;
            unsigned int b = ((base & 0xFFU) * inner + bb * edge) / outer;
            unsigned int alpha =
                (outer * 255U + CORNER_SAMPLES / 2U) / CORNER_SAMPLES;
            g_fb[idx] = alpha == 0 ? 0
                                   : ((alpha << 24) | (r << 16) |
                                      (g << 8) | b);
        }
    }
}

static int window_theme_is_light(void) {
    const char *name = oa_yui_theme_name();
    return name && (strcmp(name, "light") == 0 || strcmp(name, "latte") == 0);
}

/* Client-side iOS-style header + rounded window shape, drawn into the
 * headless xclient surface just before present. */
static void draw_window_chrome(void *user) {
    (void)user;
    if (!g_fb || g_fb_w != g_win_w || g_fb_h != g_win_h) {
        return;
    }
    int light = window_theme_is_light();
    unsigned int top;
    unsigned int bottom;
    unsigned int sep;
    unsigned int border;
    unsigned int title_color;
    unsigned int sheen_alpha;
    if (light) {
        top = g_focused ? 0xF7F7F9U : 0xEDEDF0U;
        bottom = g_focused ? 0xE7E7ECU : 0xE1E1E6U;
        sep = g_focused ? 0xCFCFD6U : 0xDADADF;
        border = g_focused ? 0xBEBEC6U : 0xD0D0D7U;
        title_color = g_focused ? 0x1C1C1EU : 0x8A8A8EU;
        sheen_alpha = g_focused ? 170U : 110U;
    } else {
        top = g_focused ? 0x303035U : 0x252529U;
        bottom = g_focused ? 0x222226U : 0x1e1e22U;
        sep = 0x17171bU;
        border = g_focused ? 0x4a4a52U : 0x2f2f35U;
        title_color = g_focused ? 0xf2f2f4U : 0x8c8c92U;
        sheen_alpha = g_focused ? 24U : 14U;
    }
    for (int y = 0; y < WIN_HEADER_H; y++) {
        unsigned int c =
            mix_rgb(top, bottom, y * 255 / (WIN_HEADER_H - 1));
        for (int x = 0; x < g_win_w; x++) {
            fb_set_opaque(x, y, c);
        }
    }
    for (int x = 1; x < g_win_w - 1; x++) {
        fb_set_opaque(x, WIN_HEADER_H - 1, sep);
    }

    const int bx0 = 15;
    const int bx1 = 34;
    const int bx2 = 53;
    unsigned int inactive_btn = light ? 0xC6C6CCU : 0x55555aU;
    unsigned int close_col = g_focused ? 0xfb5451U : inactive_btn;
    unsigned int min_col = g_focused ? 0xfdbb3dU : inactive_btn;
    unsigned int max_col = g_focused ? 0x32c24aU : inactive_btn;
    fb_draw_circle(bx0, HEADER_BTN_Y, HEADER_BTN_RADIUS, close_col);
    fb_draw_circle(bx1, HEADER_BTN_Y, HEADER_BTN_RADIUS, min_col);
    fb_draw_circle(bx2, HEADER_BTN_Y, HEADER_BTN_RADIUS, max_col);

    (void)oa_yui_draw_text_centered(HEADER_FONT, HEADER_FONT_SIZE,
                                    g_window_title, g_win_w / 2,
                                    WIN_HEADER_H / 2, title_color);

    for (int x = WIN_RADIUS; x < g_win_w - WIN_RADIUS; x++) {
        fb_set_opaque(x, 0, border);
        fb_set_opaque(x, g_win_h - 1, border);
        fb_blend_rgb(x, 1, 0xffffffU, sheen_alpha);
    }
    for (int y = WIN_RADIUS; y < g_win_h - WIN_RADIUS; y++) {
        fb_set_opaque(0, y, border);
        fb_set_opaque(g_win_w - 1, y, border);
    }
    draw_corner_mask(1, 1, border);
    draw_corner_mask(0, 1, border);
    draw_corner_mask(1, 0, border);
    draw_corner_mask(0, 0, border);
}

static int header_button_at(int x, int y) {
    if (y < 0 || y >= WIN_HEADER_H) {
        return 0;
    }
    const int xs[3] = {15, 34, 53};
    for (int i = 0; i < 3; i++) {
        int dx = x - xs[i];
        int dy = y - HEADER_BTN_Y;
        if (dx * dx + dy * dy <= 10 * 10) {
            return i + 1;
        }
    }
    return 0;
}

/* Returns non-zero when the click was consumed by the client header.
 * Returns 2 when the close button requested window exit. */
static int handle_header_press(int x, int y) {
    int button = header_button_at(x, y);
    if (button == 1) {
        return 2;
    }
    if (button == 2) {
        (void)xclient_window_minimize(g_win);
        return 1;
    }
    if (button == 3) {
        if (g_maximized) {
            (void)xclient_window_restore(g_win);
            g_maximized = 0;
        } else {
            (void)xclient_window_maximize(g_win);
            g_maximized = 1;
        }
        return 1;
    }
    if (y < WIN_HEADER_H) {
        g_drag_active = 1;
        g_drag_off_x = x;
        g_drag_off_y = y;
        return 1;
    }
    return 0;
}

static void dispatch_yui_event(const xclient_event_t *ev) {
    if (!ev) {
        return;
    }
    oa_yui_input_event_t iev;
    memset(&iev, 0, sizeof(iev));
    iev.type = ev->type;
    iev.window_id = ev->window_id;
    iev.x = ev->x;
    iev.y = ev->y;
    iev.button = ev->button;
    iev.wheel = ev->wheel;
    iev.keycode = ev->keycode;
    iev.pressed = ev->pressed;
    iev.mods = ev->mods;
    iev.ch = ev->ch;
    (void)oa_yui_dispatch_event(&iev);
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
    oa_snprintf(path, sizeof(path), YUI_OUT_DIR "/yui-shell-%s.png", name);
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
        int mocha_row = -1;
        for (int i = 0; i < 10; i++) {
            char name_id[40];
            oa_snprintf(name_id, sizeof(name_id), "files_row_%d_name", i);
            if (ui_text_equals(name_id, "mocha.json")) {
                mocha_row = i;
                break;
            }
        }
        if (mocha_row >= 0) {
            char row_id[32];
            oa_snprintf(row_id, sizeof(row_id), "files_row_%d", mocha_row);
            tap_layer(row_id);
            ok = ui_text_equals("files_preview_name", "mocha.json") &&
                 ui_text_nonempty("files_preview_excerpt");
        } else {
            ok = 0;
        }
    }
    if (ok) {
        ok = save_shot("files") == 0;
    }
    if (ok) {
        unsigned long accent = oa_yui_count_color(0x0a84ffU);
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

static int test_tasks(void) {
    int ok = ui_text_contains("tasks_page_label", "tasks") &&
             ui_text_nonempty("tasks_count_value") &&
             ui_text_nonempty("tasks_row_0_name") &&
             ui_text_nonempty("tasks_row_0_pid") &&
             ui_text_nonempty("tasks_row_0_state");
    if (ok) {
        tap_layer("tasks_row_0");
        ok = ui_text_contains("tasks_detail", "PID") &&
             ui_text_contains("tasks_detail", "UID") &&
             ui_text_contains("tasks_detail", "Memory");
    }
    if (ok) {
        tap_layer("tasks_filter_kernel");
        ok = ui_text_contains("tasks_page_label", "kernel");
    }
    if (ok) {
        tap_layer("tasks_filter_all");
        ok = ui_text_contains("tasks_page_label", "tasks");
    }
    if (ok) {
        tap_layer("tasks_refresh_btn");
        ok = ui_text_nonempty("tasks_row_0_name");
    }
    if (ok) {
        tap_layer("tasks_row_0");
        ok = ui_text_contains("tasks_detail", "PID") &&
             ui_text_contains("tasks_detail", "UID") &&
             ui_text_contains("tasks_detail", "Memory");
    }
    if (ok) {
        ok = save_shot("tasks") == 0;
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
        oa_yui_text_input("who");
        tap_layer("term_run_btn");
        ok = ui_text_contains("term_output", "evil") &&
             ui_text_contains("term_output", "tty0");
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
        ok = ui_text_equals("settings_theme_btn", "Theme: Dark");
    }
    if (ok) {
        tap_layer("settings_theme_btn");
        ok = ui_text_equals("settings_theme_btn", "Theme: Light");
    }
    if (ok) {
        ok = save_shot("settings-light") == 0;
    }
    if (ok) {
        tap_layer("settings_theme_btn");
        ok = ui_text_equals("settings_theme_btn", "Theme: Dark");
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
    } else if (strcmp(name, "tasks") == 0) {
        ok = test_tasks();
        log_value("[yui-shell] app tasks ok=", ok);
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
        char cfg_path[96];
        if (oa_user_home_path(cfg_path, sizeof(cfg_path),
                              "yui-shell-config.json") == 0) {
            fd = (int)oa_open(cfg_path,
                              OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
        }
    }
    if (fd >= 0) {
        (void)oa_write(fd, buf, (unsigned long)n);
        oa_close(fd);
    }
}

static void settings_theme_click(const char *id, void *user) {
    (void)user;
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        (void)js_module_call_event("settingsClick", layer);
    }
    const char *mode = oa_yui_theme_name();
    if (mode && mode[0]) {
        save_theme_config(mode);
    }
    g_dirty = 1;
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
    oa_snprintf(ready, sizeof(ready), YUI_OUT_DIR "/yui-ready-%ld.ok", pid);
    oa_snprintf(stop, sizeof(stop), YUI_OUT_DIR "/yui-stop-%ld.ok", pid);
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
            if (ev.type == XCLIENT_EVENT_FOCUS_IN ||
                ev.type == XCLIENT_EVENT_FOCUS_OUT) {
                int focused = ev.type == XCLIENT_EVENT_FOCUS_IN;
                if (g_focused != focused) {
                    g_focused = focused;
                    dirty = 1;
                }
                continue;
            }
            if ((ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                 ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                 ev.type == XCLIENT_EVENT_MOUSE_UP ||
                 ev.type == XCLIENT_EVENT_MOUSE_WHEEL) &&
                ev.y < WIN_HEADER_H) {
                continue;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                ev.type == XCLIENT_EVENT_MOUSE_UP ||
                ev.type == XCLIENT_EVENT_MOUSE_WHEEL ||
                ev.type == XCLIENT_EVENT_KEY_DOWN ||
                ev.type == XCLIENT_EVENT_KEY_UP) {
                dispatch_yui_event(&ev);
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
    if (g_app_json_path &&
        strstr(g_app_json_path, "apps/settings/app.json") != NULL) {
        (void)oa_yui_on_click("settings_theme_btn", settings_theme_click, NULL);
    }
    for (;;) {
        xclient_event_t ev;
        int rc;
        g_dirty = 0;
        while ((rc = xclient_poll_event(g_win, &ev)) > 0) {
            if (ev.type == XCLIENT_EVENT_CLOSE) {
                return 0;
            }
            if (ev.type == XCLIENT_EVENT_FOCUS_IN ||
                ev.type == XCLIENT_EVENT_FOCUS_OUT) {
                int focused = ev.type == XCLIENT_EVENT_FOCUS_IN;
                if (g_focused != focused) {
                    g_focused = focused;
                    g_dirty = 1;
                }
                continue;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_DOWN) {
                int consumed = handle_header_press(ev.x, ev.y);
                if (consumed == 2) {
                    return 0;
                }
                if (consumed) {
                    continue;
                }
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE && g_drag_active) {
                int new_x = g_win_x + (ev.x - g_drag_off_x);
                int new_y = g_win_y + (ev.y - g_drag_off_y);
                if (new_x != g_win_x || new_y != g_win_y) {
                    g_win_x = new_x;
                    g_win_y = new_y;
                    (void)xclient_window_move(g_win, new_x, new_y);
                }
                continue;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_UP) {
                if (g_drag_active) {
                    g_drag_active = 0;
                    continue;
                }
            }
            if ((ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                 ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                 ev.type == XCLIENT_EVENT_MOUSE_UP ||
                 ev.type == XCLIENT_EVENT_MOUSE_WHEEL) &&
                ev.y < WIN_HEADER_H) {
                continue;
            }
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                ev.type == XCLIENT_EVENT_MOUSE_UP ||
                ev.type == XCLIENT_EVENT_MOUSE_WHEEL ||
                ev.type == XCLIENT_EVENT_KEY_DOWN ||
                ev.type == XCLIENT_EVENT_KEY_UP) {
                dispatch_yui_event(&ev);
                g_dirty = 1;
            }
        }
        if (g_dirty) {
            oa_yui_render_dirty();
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
    g_window_title = title;
    g_win_x = x;
    g_win_y = y;

    if (!json_path[0]) {
        log_line("[yui-app] missing app json path\n");
        return 1;
    }
    log_line("[yui-app] start ");
    log_line(json_path);
    log_line("\n");
    log_value("[yui-app] uid=", oa_getuid());

    g_app_w = APP_W;
    g_app_h = APP_H;
    if (oa_yui_read_json_size(json_path, &g_app_w, &g_app_h) != 0) {
        g_app_w = APP_W;
        g_app_h = APP_H;
    }
    if (g_app_w < 2 * WIN_RADIUS + 2) {
        g_app_w = 2 * WIN_RADIUS + 2;
    }
    if (g_app_h < 64) {
        g_app_h = 64;
    }
    if (g_app_w > 4096) {
        g_app_w = 4096;
    }
    if (g_app_h > 4096) {
        g_app_h = 4096;
    }
    g_win_w = g_app_w;
    g_win_h = g_app_h + WIN_HEADER_H;
    log_value("[yui-app] app size w=", g_app_w);
    log_value("[yui-app] app size h=", g_app_h);

    char theme_mode[16];
    if (oa_yui_read_theme_mode("/apps/yui-shell/config.json", theme_mode,
                               sizeof(theme_mode)) != 0) {
        strcpy(theme_mode, "dark");
    }
    char theme_path[128];
    oa_snprintf(theme_path, sizeof(theme_path),
                "/apps/yui-shell/themes/%s.json", theme_mode);
    int theme_rc = oa_yui_load_theme(theme_path);
    if (theme_rc != 0) {
        strcpy(theme_mode, "dark");
        theme_rc = oa_yui_load_theme("/apps/yui-shell/themes/dark.json");
    }
    if (theme_rc == 0) {
        theme_rc = oa_yui_set_theme(theme_mode);
    }
    log_value("[yui-app] theme rc=", theme_rc);

    int rc = -1;
    for (int attempt = 0; attempt < 150; attempt++) {
        if (xclient_connect() == 0) {
            g_win = xclient_window_create(x, y, g_win_w, g_win_h, title);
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
    if (xclient_window_set_decor(g_win, XCLIENT_DECOR_HEADLESS) != 0) {
        log_line("[yui-app] headless decor failed\n");
        (void)xclient_window_destroy(g_win);
        return 1;
    }
    g_fb = (unsigned int *)xclient_window_framebuffer(g_win);
    g_fb_w = xclient_window_width(g_win);
    g_fb_h = xclient_window_height(g_win);
    if (!g_fb || g_fb_w != g_win_w || g_fb_h != g_win_h) {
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
    rc = oa_yui_set_theme(theme_mode);
    log_value("[yui-app] theme apply rc=", rc);
    if (oa_yui_set_root_offset(0, WIN_HEADER_H) != 0) {
        log_line("[yui-app] root offset failed\n");
        (void)xclient_window_destroy(g_win);
        return 1;
    }
    oa_yui_set_pre_present(draw_window_chrome, NULL);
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
