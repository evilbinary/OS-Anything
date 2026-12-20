/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * ewokos-desktop shell demo rendered with the upstream libdui SDF drawing
 * primitives, runtime theme tokens and built-in 8x16 bitmap font.  It mirrors
 * the desktop shell roles (wallpaper + MenuBar + decorated window + Dock)
 * driven by the CSS-like token table from the deploy theme JSON defaults.
 */

#include "desk_port.h"

#include <string.h>

#include "desk/theme.h"
#include "dui/dui_draw.h"
#include "dui/font.h"
#include "dui/theme.h"
#include "gfx.h"

#define OA_DESKTOP_EINVAL (-22)

static uint32_t tok_color(const char *name, uint32_t fallback) {
    uint32_t c = dui_theme_color(name);
    return c ? c : fallback;
}

static int32_t tok_px(const char *name, int32_t fallback) {
    int32_t v = dui_theme_px(name);
    return v >= 0 ? v : fallback;
}

static int32_t text_width(const char *s) {
    return s ? (int32_t)strlen(s) * 8 : 0;
}

static void draw_centered_text(gfx_t *g, int32_t x, int32_t y, int32_t w,
                               int32_t h, const char *s, uint32_t color) {
    int32_t tw = text_width(s);
    gfx_text(g, x + (w - tw) / 2, y + (h - 16) / 2, s, color, 1);
}

static void draw_menu_bar(gfx_t *g, int32_t w, int32_t menu_h) {
    uint32_t top = tok_color("--shell-menubar-bg-top", 0xFF1C1F26U);
    uint32_t bottom = tok_color("--shell-menubar-bg-bottom", 0xFF161920U);
    uint32_t border = tok_color("--shell-menubar-border", 0xFFFFFFFFU);
    uint32_t fg = tok_color("--shell-menubar-menu-fg", 0xFFC9CDD8U);
    uint32_t app_fg = tok_color("--shell-menubar-app-fg", 0xFFFFFFFFU);
    uint32_t accent = tok_color(T_TOK_ACCENT, 0xFF6EA8FFU);
    int32_t pad = tok_px("--shell-menubar-pad-left", 14);

    dui_draw_gradient(g, 0, 0, w, menu_h, 0, top, bottom, 0);
    dui_draw_rrect_fill(g, 0, menu_h - 1, w, 1, 0, border);

    int32_t logo_r = 6;
    int32_t cy = menu_h / 2;
    dui_draw_circle_fill(g, pad + logo_r, cy, logo_r, accent);
    dui_draw_circle_fill(g, pad + logo_r, cy, logo_r - 2, top | 0xFF000000U);
    gfx_text(g, pad + logo_r * 2 + 8, (menu_h - 16) / 2, "EwokOS", app_fg, 1);

    static const char *menus[] = {"File", "Edit", "View", "Window", "Help"};
    int32_t mx = pad + 88;
    for (unsigned i = 0; i < sizeof(menus) / sizeof(menus[0]); i++) {
        gfx_text(g, mx, (menu_h - 16) / 2, menus[i], fg, 1);
        mx += text_width(menus[i]) + 14;
    }

    const char *clock = "Mon 09:41";
    int32_t cw = text_width(clock);
    if (cw + 16 < w) {
        gfx_text(g, w - 14 - cw, (menu_h - 16) / 2, clock, fg, 1);
    }
}

static void draw_window(gfx_t *g, int32_t wx, int32_t wy, int32_t ww,
                        int32_t wh) {
    int32_t radius = tok_px(T_TOK_WIN_RADIUS, 10);
    int32_t title_h = tok_px(T_TOK_TITLE_H, 32);
    if (title_h > wh / 2) {
        title_h = wh / 2;
    }
    int32_t border = tok_px(T_TOK_WIN_BORDER, 1);
    if (border < 1) {
        border = 1;
    }
    uint32_t accent = tok_color(T_TOK_ACCENT, 0xFF6EA8FFU);
    uint32_t text = tok_color(T_TOK_TEXT, 0xFFFFFFFFU);
    uint32_t text2 = tok_color(T_TOK_TEXT_SECONDARY, 0xFFC9CDD8U);
    uint32_t muted = tok_color(T_TOK_TEXT_MUTED, 0xFF9AA0ACU);
    uint32_t title_top = tok_color(T_TOK_TITLEBAR_ACTIVE_TOP, 0xFF3A3D45U);
    uint32_t title_bottom =
        tok_color(T_TOK_TITLEBAR_ACTIVE_BOTTOM, 0xFF2C2F36U);
    uint32_t title_fg = tok_color(T_TOK_TITLE_FG_ACTIVE, 0xFFF5F6F8U);
    uint32_t outline = tok_color(T_TOK_WIN_BORDER_OUTER, 0x66000000U);
    uint32_t shadow = tok_color(T_TOK_WIN_SHADOW_COLOR, 0xFF000000U);
    int32_t shadow_alpha = tok_px("--win-shadow-alpha-active", 30);
    if (shadow_alpha < 0) shadow_alpha = 0;
    if (shadow_alpha > 255) shadow_alpha = 255;
    uint32_t shadow_color = T_ALPHA(shadow & 0x00FFFFFFU,
                                    (uint32_t)shadow_alpha);
    int32_t blur = tok_px(T_TOK_WIN_SHADOW_BLUR, 18);
    int32_t shadow_dy = tok_px(T_TOK_WIN_SHADOW_DY, 5);

    /* Soft window shadow from the runtime theme tokens. */
    dui_draw_shadow(g, wx, wy, ww, wh, radius, blur, shadow_dy, shadow_color);

    /* Outer frame carries the active titlebar gradient. */
    dui_draw_gradient(g, wx, wy, ww, wh, radius, title_top, title_bottom, 0);
    dui_draw_rrect_outline(g, wx, wy, ww, wh, radius, border, outline);

    /* Client content panel inside the frame. */
    int32_t cx = wx + border;
    int32_t cy = wy + title_h;
    int32_t cw = ww - border * 2;
    int32_t ch = wh - title_h - border;
    int32_t content_r = radius > border ? radius - border : 0;
    uint32_t content_bg = 0xFF1B202BU;
    dui_draw_rrect_fill(g, cx, cy, cw, ch, content_r, content_bg);
    dui_draw_rrect_outline(g, cx, cy, cw, ch, content_r, 1, 0x22FFFFFFU);

    /* Traffic-light controls: close, minimize, maximize. */
    int32_t tl_d = tok_px("--traffic-d", 12);
    if (tl_d < 6) tl_d = 6;
    int32_t tl_r = tl_d / 2;
    int32_t tl_pitch = tok_px("--traffic-pitch", 20);
    int32_t tl_pad = tok_px("--traffic-pad", 14);
    int32_t tl_y = wy + title_h / 2;
    int32_t tl_x = wx + tl_pad + tl_r;
    static const char *tl_tokens[3] = {
        "--traffic-close", "--traffic-minimize", "--traffic-maximize"};
    static const uint32_t tl_fallback[3] = {
        0xFFFF5F57U, 0xFFFEBC2EU, 0xFF28C840U};
    for (int i = 0; i < 3; i++) {
        uint32_t c = tok_color(tl_tokens[i], tl_fallback[i]);
        dui_draw_circle_fill(g, tl_x, tl_y, tl_r, c);
        dui_draw_circle_fill(g, tl_x - tl_r / 3, tl_y - tl_r / 3,
                             tl_r / 3, 0x38FFFFFFU);
        tl_x += tl_pitch;
    }

    const char *title = "About EwokOS Desktop";
    int32_t title_x = wx + (ww - text_width(title)) / 2;
    gfx_text(g, title_x, wy + (title_h - 16) / 2, title, title_fg, 1);

    /* App icon tile in the content area. */
    int32_t tile = 34;
    int32_t tx = cx + 14;
    int32_t ty = cy + 12;
    uint32_t tile_top = tok_color("--shell-icon-demo-top", 0xFF7C6CFFU);
    uint32_t tile_bottom = tok_color("--shell-icon-demo-bottom", 0xFF4B3FD6U);
    dui_draw_gradient(g, tx, ty, tile, tile, 8, tile_top, tile_bottom, 0);
    draw_centered_text(g, tx, ty, tile, tile, "E", 0xFFFFFFFFU);

    int32_t text_x = tx + tile + 12;
    gfx_text(g, text_x, cy + 12, "EwokOS Desktop", text, 1);
    gfx_text(g, text_x, cy + 31, "Desk Protocol v1.1", text2, 1);
    gfx_text(g, text_x, cy + 50, "OS-Anything EL0 port", muted, 1);

    if (ch >= 78) {
        uint32_t btn_bg = accent;
        int32_t btn_x = tx;
        int32_t btn_y = cy + ch - 30;
        int32_t btn_w = 96;
        int32_t btn_h = 22;
        dui_draw_rrect_fill(g, btn_x, btn_y, btn_w, btn_h, 6, btn_bg);
        draw_centered_text(g, btn_x, btn_y, btn_w, btn_h, "GET STARTED",
                           0xFFFFFFFFU);
        dui_draw_circle_fill(g, btn_x + btn_w + 16, btn_y + btn_h / 2, 4,
                             0xFF65D9A7U);
        gfx_text(g, btn_x + btn_w + 26, btn_y + 3, "DESK", text2, 1);
    }
}

static void draw_dock(gfx_t *g, int32_t w, int32_t h) {
    int32_t dock_h = tok_px("--shell-dock-height", 72);
    int32_t dock_w = w - 120;
    if (dock_w < 260) dock_w = w - 40;
    if (dock_w > 360) dock_w = 360;
    if (dock_h > h / 2) dock_h = h / 2;
    int32_t dock_x = (w - dock_w) / 2;
    int32_t dock_y = h - dock_h - 6;
    int32_t dock_r = tok_px("--shell-dock-radius", 18);
    uint32_t top = tok_color("--shell-dock-bg-top", 0xFF232730U);
    uint32_t bottom = tok_color("--shell-dock-bg-bottom", 0xFF191C22U);
    uint32_t border = tok_color("--shell-dock-border", 0xFFFFFFFFU);
    uint32_t shadow = tok_color("--shell-dock-shadow", 0xFF000000U);
    int32_t blur = tok_px("--shell-dock-shadow-blur", 20);
    int32_t shadow_dy = tok_px("--shell-dock-shadow-dy", 6);

    dui_draw_shadow(g, dock_x, dock_y, dock_w, dock_h, dock_r, blur,
                    shadow_dy, shadow);
    dui_draw_gradient(g, dock_x, dock_y, dock_w, dock_h, dock_r, top, bottom,
                      0);
    dui_draw_rrect_outline(g, dock_x, dock_y, dock_w, dock_h, dock_r, 1,
                           border);

    int32_t icon = tok_px("--shell-dock-icon-size", 48);
    int32_t gap = tok_px("--shell-dock-icon-gap", 16);
    int32_t radius = tok_px("--shell-dock-icon-radius", 12);
    int n = 4;
    int32_t total = icon * n + gap * (n - 1);
    if (icon + gap > dock_w - 8) {
        icon = 32;
        gap = 8;
        total = icon * n + gap * (n - 1);
    }
    int32_t ix = dock_x + (dock_w - total) / 2;
    int32_t iy = dock_y + (dock_h - icon) / 2;
    if (iy < dock_y + 4) iy = dock_y + 4;

    static const char *top_tokens[4] = {
        "--shell-icon-files-top", "--shell-icon-terminal-top",
        "--shell-icon-demo-top", "--shell-icon-settings-top"};
    static const char *bottom_tokens[4] = {
        "--shell-icon-files-bottom", "--shell-icon-terminal-bottom",
        "--shell-icon-demo-bottom", "--shell-icon-settings-bottom"};
    static const uint32_t top_fallback[4] = {
        0xFF5AC8FAU, 0xFF3A3F4AU, 0xFF7C6CFFU, 0xFF7A8699U};
    static const uint32_t bottom_fallback[4] = {
        0xFF2F7CF6U, 0xFF20242CU, 0xFF4B3FD6U, 0xFF4C5666U};
    static const char *glyphs[4] = {"F", "T", "E", "S"};
    uint32_t dot = tok_color("--shell-dock-dot-active", 0xFFFFFFFFU);
    uint32_t glyph_fg = tok_color("--shell-icon-glyph", 0xFFFFFFFFU);

    for (int i = 0; i < n; i++) {
        uint32_t ctop = tok_color(top_tokens[i], top_fallback[i]);
        uint32_t cbot = tok_color(bottom_tokens[i], bottom_fallback[i]);
        dui_draw_gradient(g, ix, iy, icon, icon, radius, ctop, cbot, 0);
        dui_draw_rrect_outline(g, ix, iy, icon, icon, radius, 1,
                               0x33FFFFFFU);
        draw_centered_text(g, ix, iy, icon, icon, glyphs[i], glyph_fg);
        if (i == 2) {
            dui_draw_circle_fill(g, ix + icon / 2,
                                 iy + icon + 4, 2, dot);
        }
        ix += icon + gap;
    }
}

int oa_desktop_render_demo(oa_desktop_display_t *d) {
    if (!d || !d->gfx.px || d->width == 0 || d->height == 0) {
        return OA_DESKTOP_EINVAL;
    }
    gfx_t *g = &d->gfx;
    int32_t w = (int32_t)d->width;
    int32_t h = (int32_t)d->height;

    dui_draw_clear_clip();
    uint32_t wp_top = tok_color("--shell-wallpaper-top", 0xFF0A1428U);
    uint32_t wp_bottom = tok_color("--shell-wallpaper-bottom", 0xFF1B2B4DU);
    uint32_t glow = tok_color("--shell-wallpaper-glow", 0xFF2E55A8U);
    dui_draw_gradient(g, 0, 0, w, h, 0, wp_top, wp_bottom, 0);
    dui_draw_circle_fill(g, w * 3 / 4, h / 3, h / 4,
                         T_ALPHA(glow & 0x00FFFFFFU, 24));

    int32_t menu_h = tok_px("--shell-menubar-height", 32);
    if (menu_h > h / 4) menu_h = h / 4;
    draw_menu_bar(g, w, menu_h);

    int32_t dock_h = tok_px("--shell-dock-height", 72);
    if (dock_h > h / 2) dock_h = h / 2;
    int32_t dock_y = h - dock_h - 6;
    int32_t win_w = w - 140;
    if (win_w < 240) win_w = w - 40;
    if (win_w < 160) win_w = w;
    int32_t win_x = (w - win_w) / 2;
    int32_t win_y = menu_h + 10;
    int32_t win_h = dock_y - win_y - 14;
    if (win_h < 80) win_h = h - menu_h - 20;
    if (win_h < 60) win_h = h - 10;
    draw_window(g, win_x, win_y, win_w, win_h);
    draw_dock(g, w, h);
    return 0;
}
