/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Fallback libdui font implementation for OS-Anything.
 *
 * Upstream dui_font.c talks to the EwokOS fontd/FreeType/libtinyjson stack.
 * The OS-Anything port keeps the same public dui_font/dui_text API but draws
 * with the built-in 8x16 bitmap font from gfx.h, so desktop UI code compiles
 * and renders without TTF files or a font service.
 */

#include "dui/font.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "gfx.h"

struct dui_font {
    int32_t index;
};

static struct dui_font g_fonts[DUI_FONT_ROLE_MAX];
static bool g_font_inited;

static int32_t font_scale(int32_t px) {
    if (px >= 64) {
        return 4;
    }
    if (px >= 32) {
        return 2;
    }
    return 1;
}

bool dui_font_init(void) {
    for (int i = 0; i < DUI_FONT_ROLE_MAX; i++) {
        g_fonts[i].index = i;
    }
    g_font_inited = true;
    return true;
}

bool dui_font_init_config(const char *path) {
    (void)path;
    return dui_font_init();
}

void dui_font_shutdown(void) {
    g_font_inited = false;
}

bool dui_font_ready(void) {
    return g_font_inited;
}

dui_font_t *dui_font_role(dui_font_role_t role) {
    if (!g_font_inited) {
        (void)dui_font_init();
    }
    if ((int)role < 0 || (int)role >= DUI_FONT_ROLE_MAX) {
        role = DUI_FONT_ROLE_DEFAULT;
    }
    return &g_fonts[(int)role];
}

dui_font_t *dui_font_family(const char *name) {
    (void)name;
    return dui_font_role(DUI_FONT_ROLE_DEFAULT);
}

const char *dui_font_name(dui_font_t *f) {
    (void)f;
    return "osa-8x16";
}

int32_t dui_font_height(dui_font_t *f, int32_t px) {
    (void)f;
    return 16 * font_scale(px);
}

static uint32_t utf8_codepoints(const char *text) {
    if (!text) {
        return 0;
    }
    uint32_t n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        if ((*p & 0xC0U) != 0x80U) {
            n++;
        }
        p++;
    }
    return n;
}

int32_t dui_text_width(dui_font_t *f, int32_t px, const char *text) {
    (void)f;
    return (int32_t)(utf8_codepoints(text) * 8U * (uint32_t)font_scale(px));
}

static void blend_pixel(gfx_t *g, int32_t x, int32_t y, uint32_t color) {
    if (!g || !g->px || x < 0 || y < 0 || x >= g->w || y >= g->h) {
        return;
    }
    uint32_t *p = &g->px[(uint32_t)y * (uint32_t)g->stride_px + (uint32_t)x];
    uint32_t sa = color >> 24;
    if (sa == 0U) {
        return;
    }
    if (sa == 255U) {
        *p = color | 0xFF000000U;
        return;
    }
    uint32_t dst = *p;
    uint32_t da = dst >> 24;
    if (da == 0U) {
        *p = color;
        return;
    }
    uint32_t inv = 255U - sa;
    uint32_t dw = da * inv / 255U;
    uint32_t out_a = sa + dw;
    if (out_a == 0U) {
        return;
    }
    uint32_t sr = (color >> 16) & 255U;
    uint32_t sg = (color >> 8) & 255U;
    uint32_t sb = color & 255U;
    uint32_t dr = (dst >> 16) & 255U;
    uint32_t dg = (dst >> 8) & 255U;
    uint32_t db = dst & 255U;
    uint32_t r = (sr * sa + dr * dw) / out_a;
    uint32_t gg = (sg * sa + dg * dw) / out_a;
    uint32_t b = (sb * sa + db * dw) / out_a;
    if (r > 255U) r = 255U;
    if (gg > 255U) gg = 255U;
    if (b > 255U) b = 255U;
    *p = (out_a << 24) | (r << 16) | (gg << 8) | b;
}

static void draw_text_clipped(gfx_t *g, int32_t px, int32_t x, int32_t y,
                              const char *text, uint32_t color, bool bold,
                              bool has_clip, int32_t cx, int32_t cy,
                              int32_t cw, int32_t ch) {
    if (!g || !g->px || !text || (color >> 24) == 0U) {
        return;
    }
    int32_t scale = font_scale(px);
    int32_t x0 = 0;
    int32_t y0 = 0;
    int32_t x1 = g->w;
    int32_t y1 = g->h;
    if (has_clip) {
        if (cx > x0) x0 = cx;
        if (cy > y0) y0 = cy;
        if (cx + cw < x1) x1 = cx + cw;
        if (cy + ch < y1) y1 = cy + ch;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        unsigned int cp = *p;
        if (cp >= 0x80U) {
            int extra = 0;
            if ((cp & 0xE0U) == 0xC0U) {
                extra = 1;
            } else if ((cp & 0xF0U) == 0xE0U) {
                extra = 2;
            } else if ((cp & 0xF8U) == 0xF0U) {
                extra = 3;
            }
            for (int i = 0; i < extra && p[1] != 0; i++) {
                p++;
            }
            p++;
            x += 8 * scale;
            continue;
        }
        p++;
        unsigned char glyph = (cp >= 32U && cp < 127U) ? (unsigned char)cp : '?';
        const unsigned char *rows = gfx_font8x16[glyph - 32U];
        for (int32_t gy = 0; gy < 16; gy++) {
            unsigned char bits = rows[gy];
            for (int32_t gx = 0; gx < 8; gx++) {
                if ((bits & (0x80U >> gx)) == 0U) {
                    continue;
                }
                for (int32_t sy = 0; sy < scale; sy++) {
                    int32_t py = y + gy * scale + sy;
                    if (py < y0 || py >= y1) {
                        continue;
                    }
                    for (int32_t sx = 0; sx < scale; sx++) {
                        int32_t pxx = x + gx * scale + sx;
                        if (pxx >= x0 && pxx < x1) {
                            blend_pixel(g, pxx, py, color);
                        }
                        if (bold && pxx + 1 >= x0 && pxx + 1 < x1) {
                            blend_pixel(g, pxx + 1, py, color);
                        }
                    }
                }
            }
        }
        x += 8 * scale;
    }
}

void dui_text_draw(gfx_t *g, dui_font_t *f, int32_t px,
                   int32_t x, int32_t y, const char *text, uint32_t color) {
    (void)f;
    draw_text_clipped(g, px, x, y, text, color, false, false, 0, 0, 0, 0);
}

void dui_text_draw_clipped(gfx_t *g, dui_font_t *f, int32_t px,
                           int32_t x, int32_t y, const char *text,
                           uint32_t color, bool has_clip,
                           int32_t cx, int32_t cy, int32_t cw, int32_t ch) {
    (void)f;
    draw_text_clipped(g, px, x, y, text, color, false, has_clip, cx, cy, cw,
                      ch);
}

void dui_text_draw_styled(gfx_t *g, dui_font_t *f, int32_t px,
                          int32_t x, int32_t y, const char *text,
                          uint32_t color, bool bold, bool has_clip,
                          int32_t cx, int32_t cy, int32_t cw, int32_t ch) {
    (void)f;
    draw_text_clipped(g, px, x, y, text, color, bold, has_clip, cx, cy, cw,
                      ch);
}

static void draw_box_common(gfx_t *g, dui_font_t *f, int32_t px,
                            int32_t x, int32_t y, int32_t w, int32_t h,
                            const char *text, uint32_t color,
                            dui_align_t align, bool vcenter, bool bold,
                            bool has_clip, int32_t cx, int32_t cy,
                            int32_t cw, int32_t ch) {
    int32_t tw = dui_text_width(f, px, text);
    int32_t th = dui_font_height(f, px);
    int32_t tx = x;
    int32_t ty = y;
    if (w > 0) {
        if (align == DUI_ALIGN_CENTER) {
            tx = x + (w - tw) / 2;
        } else if (align == DUI_ALIGN_RIGHT) {
            tx = x + w - tw;
        }
    }
    if (vcenter) {
        ty = y + (h - th) / 2;
    }
    bool clip = has_clip;
    int32_t ccx = cx;
    int32_t ccy = cy;
    int32_t ccw = cw;
    int32_t cch = ch;
    if (w > 0 && !clip) {
        clip = true;
        ccx = x;
        ccy = y;
        ccw = w;
        cch = h;
    }
    draw_text_clipped(g, px, tx, ty, text, color, bold, clip, ccx, ccy, ccw,
                      cch);
}

void dui_text_draw_box(gfx_t *g, dui_font_t *f, int32_t px,
                       int32_t x, int32_t y, int32_t w, int32_t h,
                       const char *text, uint32_t color,
                       dui_align_t align, bool vcenter) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, false,
                    false, 0, 0, 0, 0);
}

void dui_text_draw_box_clipped(gfx_t *g, dui_font_t *f, int32_t px,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               const char *text, uint32_t color,
                               dui_align_t align, bool vcenter,
                               bool has_clip, int32_t cx, int32_t cy,
                               int32_t cw, int32_t ch) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, false,
                    has_clip, cx, cy, cw, ch);
}

void dui_text_draw_box_styled(gfx_t *g, dui_font_t *f, int32_t px,
                              int32_t x, int32_t y, int32_t w, int32_t h,
                              const char *text, uint32_t color, bool bold,
                              dui_align_t align, bool vcenter,
                              bool has_clip, int32_t cx, int32_t cy,
                              int32_t cw, int32_t ch) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, bold,
                    has_clip, cx, cy, cw, ch);
}
