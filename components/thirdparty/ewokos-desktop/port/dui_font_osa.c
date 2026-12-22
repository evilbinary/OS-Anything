/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * libdui font implementation for OS-Anything.
 *
 * On the microkernel EL0 target glyphs are rasterized from the deployed
 * TrueType face (/usr/system/fonts/SarasaMonoSC-Regular.ttf) through the
 * `nsh_osa_helper` Rust library, using the same skrifa metrics as the NSH
 * layout engine.  Host builds / missing font fall back to the 8x16 bitmap
 * font so the port stays self-contained and host unit tests remain valid.
 */

#include "dui/font.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "gfx.h"

#if defined(__ELF__) && defined(__aarch64__)
#define OSA_TTF_HELPER 1
#else
#define OSA_TTF_HELPER 0
#endif

#if OSA_TTF_HELPER
extern int osa_nsh_font_face_metrics_64(int32_t px, int32_t *ascender_64,
                                        int32_t *height_64)
    __attribute__((weak));
extern const uint8_t *osa_nsh_font_glyph(int32_t px, uint32_t cp,
                                         int32_t *advance_64, int32_t *left,
                                         int32_t *top, int32_t *w, int32_t *h,
                                         int32_t *ascender_64,
                                         int32_t *height_64)
    __attribute__((weak));
#endif

struct dui_font {
    int32_t index;
};

static struct dui_font g_fonts[DUI_FONT_ROLE_MAX];
static bool g_font_inited;
static bool g_ttf_probed;
static bool g_ttf_ok;

static bool ttf_available(void) {
#if OSA_TTF_HELPER
    if (g_ttf_probed) {
        return g_ttf_ok;
    }
    if (!osa_nsh_font_face_metrics_64 || !osa_nsh_font_glyph) {
        g_ttf_ok = false;
    } else {
        int32_t ascender = 0;
        int32_t height = 0;
        g_ttf_ok = osa_nsh_font_face_metrics_64(16, &ascender, &height) != 0;
    }
    g_ttf_probed = true;
    return g_ttf_ok;
#else
    return false;
#endif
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

void dui_font_shutdown(void) { g_font_inited = false; }
bool dui_font_ready(void) { return g_font_inited; }

dui_font_t *dui_font_role(dui_font_role_t role) {
    if (!g_font_inited) (void)dui_font_init();
    if ((int)role < 0 || (int)role >= DUI_FONT_ROLE_MAX)
        role = DUI_FONT_ROLE_DEFAULT;
    return &g_fonts[(int)role];
}

dui_font_t *dui_font_family(const char *name) {
    (void)name;
    return dui_font_role(DUI_FONT_ROLE_DEFAULT);
}

const char *dui_font_name(dui_font_t *f) {
    (void)f;
    return ttf_available() ? "sarasa-mono-sc" : "osa-8x16";
}

/* ---- UTF-8 --------------------------------------------------------------- */

static uint32_t utf8_next(const unsigned char **pp) {
    const unsigned char *p = *pp;
    uint32_t c = *p++;
    if (c == 0) {
        *pp = p - 1;
        return 0;
    }
    if (c < 0x80) {
        *pp = p;
        return c;
    }
    int extra = 0;
    if ((c & 0xE0) == 0xC0) {
        c &= 0x1F;
        extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
        c &= 0x0F;
        extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
        c &= 0x07;
        extra = 3;
    } else {
        *pp = p;
        return 0xFFFD;
    }
    for (int i = 0; i < extra; i++) {
        if ((p[0] & 0xC0) != 0x80) {
            *pp = p;
            return 0xFFFD;
        }
        c = (c << 6) | (uint32_t)(p[0] & 0x3F);
        p++;
    }
    *pp = p;
    return c;
}

static uint32_t utf8_codepoints(const char *text) {
    if (!text) return 0;
    uint32_t n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t c = utf8_next(&p);
        (void)c;
        n++;
    }
    return n;
}

/* ---- TTF-backed metrics -------------------------------------------------- */

static int32_t clamp_px(int32_t px) {
    if (px < DUI_FONT_MIN_PX) return DUI_FONT_MIN_PX;
    return px;
}

static int32_t clamp_raw_px(int32_t px) {
    if (px < 8) return 8;
    if (px > 128) return 128;
    return px;
}

#if OSA_TTF_HELPER
static int32_t ttf_face_metrics(int32_t px, int32_t *ascender,
                                int32_t *height) {
    int32_t a64 = px * 64, h64 = (int32_t)((float)px * 1.33f * 64.0f + 0.5f);
    if (!osa_nsh_font_face_metrics_64(px, &a64, &h64)) {
        *ascender = px;
        *height = px;
        return 0;
    }
    int32_t a = (a64 + 32) >> 6;
    int32_t h = (h64 + 32) >> 6;
    if (a <= 0) a = px;
    if (h <= 0) h = px;
    *ascender = a;
    *height = h;
    return 1;
}

static int32_t ttf_width_64(int32_t px, const char *text) {
    if (!text) return 0;
    int64_t pen = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        int32_t adv = 0, left = 0, top = 0, w = 0, h = 0, a = 0, hh = 0;
        const uint8_t *bmp = osa_nsh_font_glyph(px, cp, &adv, &left, &top,
                                                &w, &h, &a, &hh);
        (void)bmp;
        (void)left;
        (void)top;
        (void)w;
        (void)h;
        if (adv <= 0) adv = (cp > 0x2E80) ? px * 64 : (px * 64) / 2;
        pen += adv;
    }
    return (int32_t)pen;
}
#endif

int32_t dui_font_height(dui_font_t *f, int32_t px) {
    (void)f;
    px = clamp_px(px);
#if OSA_TTF_HELPER
    if (ttf_available()) {
        int32_t asc = 0, h = 0;
        if (ttf_face_metrics(px, &asc, &h)) return h;
    }
#endif
    int32_t scale = px >= 64 ? 4 : (px >= 32 ? 2 : 1);
    return 16 * scale;
}

int32_t dui_text_width(dui_font_t *f, int32_t px, const char *text) {
    (void)f;
    if (!text) return 0;
    px = clamp_px(px);
#if OSA_TTF_HELPER
    if (ttf_available()) {
        return (ttf_width_64(px, text) + 32) >> 6;
    }
#endif
    int32_t scale = px >= 64 ? 4 : (px >= 32 ? 2 : 1);
    return (int32_t)(utf8_codepoints(text) * 8U * (uint32_t)scale);
}

/* ---- pixel blending ------------------------------------------------------ */

static void blend_over(gfx_t *g, int32_t x, int32_t y, uint32_t color,
                       uint32_t cov) {
    if (!g || !g->px || x < 0 || y < 0 || x >= g->w || y >= g->h) return;
    if (cov == 0) return;
    uint32_t ca = color >> 24;
    if (ca == 0) return;
    uint32_t sa = (ca * cov + 127u) / 255u;
    if (sa == 0) return;
    uint32_t *p =
        &g->px[(uint32_t)y * (uint32_t)g->stride_px + (uint32_t)x];
    uint32_t sr = (color >> 16) & 255u, sg = (color >> 8) & 255u,
             sb = color & 255u;
    uint32_t dst = *p;
    if (sa == 255u) {
        *p = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
        return;
    }
    uint32_t da = dst >> 24;
    uint32_t inv = 255u - sa;
    uint32_t dw = (da * inv + 127u) / 255u;
    uint32_t out_a = sa + dw;
    if (out_a == 0) {
        *p = 0;
        return;
    }
    uint32_t dr = (dst >> 16) & 255u, dg = (dst >> 8) & 255u,
             db = dst & 255u;
    uint32_t r = (sr * sa + dr * dw) / out_a;
    uint32_t gg = (sg * sa + dg * dw) / out_a;
    uint32_t b = (sb * sa + db * dw) / out_a;
    if (out_a > 255u) out_a = 255u;
    if (r > 255u) r = 255u;
    if (gg > 255u) gg = 255u;
    if (b > 255u) b = 255u;
    *p = (out_a << 24) | (r << 16) | (gg << 8) | b;
}

/* ---- TTF drawing --------------------------------------------------------- */

#if OSA_TTF_HELPER
static void ttf_blit_glyph(gfx_t *g, int32_t dx, int32_t dy,
                           const uint8_t *bmp, int32_t bw, int32_t bh,
                           uint32_t color, bool bold, int32_t cx0, int32_t cy0,
                           int32_t cx1, int32_t cy1) {
    if (!g || !g->px || !bmp || bw <= 0 || bh <= 0) return;
    int32_t draw_w = bold ? bw + 1 : bw;
    int32_t sx0 = dx < cx0 ? cx0 - dx : 0;
    int32_t sy0 = dy < cy0 ? cy0 - dy : 0;
    int32_t sx1 = (dx + draw_w > cx1) ? cx1 - dx : draw_w;
    int32_t sy1 = (dy + bh > cy1) ? cy1 - dy : bh;
    if (sx0 >= sx1 || sy0 >= sy1) return;
    for (int32_t j = sy0; j < sy1; j++) {
        const uint8_t *srow = bmp + (size_t)j * (size_t)bw;
        int32_t py = dy + j;
        if (py < 0 || py >= g->h) continue;
        for (int32_t i = sx0; i < sx1; i++) {
            uint32_t cov;
            if (!bold) {
                cov = i < bw ? srow[i] : 0u;
            } else {
                uint32_t c0 = i < bw ? srow[i] : 0u;
                uint32_t c1 = i > 0 && i - 1 < bw ? srow[i - 1] : 0u;
                cov = c0 + ((c1 * 135u) >> 8);
                if (cov > 255u) cov = 255u;
            }
            if (cov) blend_over(g, dx + i, py, color, cov);
        }
    }
}

static void ttf_draw_text(gfx_t *g, int32_t px, int32_t x, int32_t y,
                          const char *text, uint32_t color, bool bold,
                          int32_t max_w, bool has_clip, int32_t cx, int32_t cy,
                          int32_t cw, int32_t ch) {
    if (!g || !g->px || !text || !text[0]) return;
    int32_t cx0 = 0, cy0 = 0, cx1 = g->w, cy1 = g->h;
    if (has_clip) {
        if (cw <= 0 || ch <= 0) return;
        if (cx > cx0) cx0 = cx;
        if (cy > cy0) cy0 = cy;
        if (cx + cw < cx1) cx1 = cx + cw;
        if (cy + ch < cy1) cy1 = cy + ch;
        if (cx0 >= cx1 || cy0 >= cy1) return;
    }
    int32_t asc = px, fh = px;
    if (!ttf_face_metrics(px, &asc, &fh)) return;
    int32_t baseline_y = y + asc;
    int64_t pen_64 = 0;
    int64_t max_w_64 = max_w > 0 ? (int64_t)max_w * 64 : 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        int32_t adv = 0, left = 0, top = 0, w = 0, h = 0, a = 0, hh = 0;
        const uint8_t *bmp = osa_nsh_font_glyph(px, cp, &adv, &left, &top,
                                                &w, &h, &a, &hh);
        if (adv <= 0)
            adv = (cp > 0x2E80) ? px * 64 : (px * 64) / 2;
        if (max_w_64 > 0 && pen_64 + adv > max_w_64) break;
        if (bmp && w > 0 && h > 0) {
            int32_t gx = x + (int32_t)((pen_64 + 32) >> 6) + left;
            int32_t gy = baseline_y - top;
            ttf_blit_glyph(g, gx, gy, bmp, w, h, color, bold, cx0, cy0, cx1,
                           cy1);
        }
        pen_64 += adv;
    }
}
#endif /* OSA_TTF_HELPER */

/* ---- 8x16 bitmap fallback ------------------------------------------------ */

static void bitmap_blend_pixel(gfx_t *g, int32_t x, int32_t y, uint32_t color) {
    if (!g || !g->px || x < 0 || y < 0 || x >= g->w || y >= g->h) return;
    uint32_t sa = color >> 24;
    if (sa == 0U) return;
    if (sa == 255U) {
        g->px[(uint32_t)y * (uint32_t)g->stride_px + (uint32_t)x] =
            color | 0xFF000000U;
        return;
    }
    blend_over(g, x, y, color, 255u);
}

static void bitmap_draw_clipped(gfx_t *g, int32_t px, int32_t x, int32_t y,
                                const char *text, uint32_t color, bool bold,
                                bool has_clip, int32_t cx, int32_t cy,
                                int32_t cw, int32_t ch) {
    if (!g || !g->px || !text || (color >> 24) == 0U) return;
    int32_t scale = px >= 64 ? 4 : (px >= 32 ? 2 : 1);
    int32_t x0 = 0, y0 = 0, x1 = g->w, y1 = g->h;
    if (has_clip) {
        if (cx > x0) x0 = cx;
        if (cy > y0) y0 = cy;
        if (cx + cw < x1) x1 = cx + cw;
        if (cy + ch < y1) y1 = cy + ch;
    }
    if (x0 >= x1 || y0 >= y1) return;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp >= 0x80U) {
            x += 8 * scale;
            continue;
        }
        unsigned char glyph =
            (cp >= 32U && cp < 127U) ? (unsigned char)cp : '?';
        const unsigned char *rows = gfx_font8x16[glyph - 32U];
        for (int32_t gy = 0; gy < 16; gy++) {
            unsigned char bits = rows[gy];
            for (int32_t gx = 0; gx < 8; gx++) {
                if ((bits & (0x80U >> gx)) == 0U) continue;
                for (int32_t sy = 0; sy < scale; sy++) {
                    int32_t py = y + gy * scale + sy;
                    if (py < y0 || py >= y1) continue;
                    for (int32_t sx = 0; sx < scale; sx++) {
                        int32_t pxx = x + gx * scale + sx;
                        if (pxx >= x0 && pxx < x1)
                            bitmap_blend_pixel(g, pxx, py, color);
                        if (bold && pxx + 1 >= x0 && pxx + 1 < x1)
                            bitmap_blend_pixel(g, pxx + 1, py, color);
                    }
                }
            }
        }
        x += 8 * scale;
    }
}

/* ---- public drawing API -------------------------------------------------- */

void dui_text_draw_clipped(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                           int32_t y, const char *text, uint32_t color,
                           bool has_clip, int32_t cx, int32_t cy, int32_t cw,
                           int32_t ch) {
    (void)f;
    px = clamp_raw_px(px);
    if (!text || !text[0]) return;
#if OSA_TTF_HELPER
    if (ttf_available()) {
        ttf_draw_text(g, px, x, y, text, color, false, 0, has_clip, cx, cy,
                      cw, ch);
        return;
    }
#endif
    bitmap_draw_clipped(g, px, x, y, text, color, false, has_clip, cx, cy, cw,
                        ch);
}

void dui_text_draw_styled(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                          int32_t y, const char *text, uint32_t color,
                          bool bold, bool has_clip, int32_t cx, int32_t cy,
                          int32_t cw, int32_t ch) {
    (void)f;
    px = clamp_raw_px(px);
    if (!text || !text[0]) return;
#if OSA_TTF_HELPER
    if (ttf_available()) {
        ttf_draw_text(g, px, x, y, text, color, bold, 0, has_clip, cx, cy, cw,
                      ch);
        return;
    }
#endif
    bitmap_draw_clipped(g, px, x, y, text, color, bold, has_clip, cx, cy, cw,
                        ch);
}

static void draw_box_common(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                            int32_t y, int32_t w, int32_t h, const char *text,
                            uint32_t color, dui_align_t align, bool vcenter,
                            bool bold, bool has_clip, int32_t cx, int32_t cy,
                            int32_t cw, int32_t ch) {
    if (!text || !text[0]) return;
    px = clamp_raw_px(px);
    int32_t tw = dui_text_width(f, px, text);
    int32_t th = dui_font_height(f, px);
    int32_t tx = x;
    if (w > 0) {
        if (align == DUI_ALIGN_CENTER)
            tx = x + (w - tw) / 2;
        else if (align == DUI_ALIGN_RIGHT)
            tx = x + w - tw;
    }
    int32_t ty = y;
    if (vcenter) ty = y + (h - th) / 2;
#if OSA_TTF_HELPER
    if (ttf_available()) {
        int32_t max_w = w > 0 ? x + w - tx : 0;
        ttf_draw_text(g, px, tx, ty, text, color, bold, max_w, has_clip, cx,
                      cy, cw, ch);
        return;
    }
#endif
    bitmap_draw_clipped(g, px, tx, ty, text, color, bold, has_clip, cx, cy, cw,
                        ch);
}

void dui_text_draw(gfx_t *g, dui_font_t *f, int32_t px, int32_t x, int32_t y,
                   const char *text, uint32_t color) {
    dui_text_draw_clipped(g, f, px, x, y, text, color, false, 0, 0, 0, 0);
}

void dui_text_draw_box(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                       int32_t y, int32_t w, int32_t h, const char *text,
                       uint32_t color, dui_align_t align, bool vcenter) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, false,
                    false, 0, 0, 0, 0);
}

void dui_text_draw_box_clipped(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                               int32_t y, int32_t w, int32_t h,
                               const char *text, uint32_t color,
                               dui_align_t align, bool vcenter, bool has_clip,
                               int32_t cx, int32_t cy, int32_t cw,
                               int32_t ch) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, false,
                    has_clip, cx, cy, cw, ch);
}

void dui_text_draw_box_styled(gfx_t *g, dui_font_t *f, int32_t px, int32_t x,
                              int32_t y, int32_t w, int32_t h,
                              const char *text, uint32_t color, bool bold,
                              dui_align_t align, bool vcenter, bool has_clip,
                              int32_t cx, int32_t cy, int32_t cw, int32_t ch) {
    draw_box_common(g, f, px, x, y, w, h, text, color, align, vcenter, bold,
                    has_clip, cx, cy, cw, ch);
}
