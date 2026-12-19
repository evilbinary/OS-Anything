/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * LVGL 9.6.1 port to libuser (tick + display.v1) and PNG screenshot encoder.
 */

#include "lvgl_port.h"

#include <stddef.h>
#include <stdint.h>

#if defined(__riscv) && __riscv_xlen == 32
/*
 * ESP32-C3 baremetal kernel builds link LVGL directly and provide their own
 * display/tick glue; the libuser EL0 port below is not used.
 */
#else

#include "libuser.h"

#ifndef OA_LVGL_ENOSYS
#define OA_LVGL_ENOSYS (-95)
#endif
#ifndef OA_LVGL_EIO
#define OA_LVGL_EIO (-5)
#endif
#ifndef OA_LVGL_EINVAL
#define OA_LVGL_EINVAL (-22)
#endif

#define OA_LVGL_PNG_MAX_WIDTH 1024U

static int g_lvgl_inited;
static unsigned char g_png_chunk[5 + 1 + 3 * OA_LVGL_PNG_MAX_WIDTH + 4];

static void lvgl_zero(void *dst, size_t n) {
    unsigned char *p = (unsigned char *)dst;
    while (n--) {
        *p++ = 0;
    }
}

static uint32_t lvgl_tick_cb(void) {
    long ms = oa_clock_ms();
    return ms > 0 ? (uint32_t)ms : 0U;
}

int oa_lvgl_port_init(void) {
    if (!g_lvgl_inited) {
        lv_init();
        lv_tick_set_cb(lvgl_tick_cb);
        g_lvgl_inited = 1;
    }
    return 0;
}

uint32_t oa_lvgl_port_tick_ms(void) {
    return lvgl_tick_cb();
}

uint32_t oa_lvgl_checksum(const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < len; i++) {
        hash ^= (uint32_t)p[i];
        hash *= 16777619U;
    }
    return hash;
}

static uint16_t lvgl_color16(uint32_t rgb, unsigned int format) {
    uint32_t r = (rgb >> 16) & 0xffU;
    uint32_t g = (rgb >> 8) & 0xffU;
    uint32_t b = rgb & 0xffU;
    if (format == OA_DISPLAY_FMT_RGB555) {
        return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    }
    if (format == OA_DISPLAY_FMT_BGR565) {
        return (uint16_t)(((b << 8) & 0xf800U) | ((g << 3) & 0x07e0U) |
                          (r >> 3));
    }
    return (uint16_t)(((r << 8) & 0xf800U) | ((g << 3) & 0x07e0U) |
                      (b >> 3));
}

static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area,
                          uint8_t *px_map) {
    oa_lvgl_port_display_t *d =
        (oa_lvgl_port_display_t *)lv_display_get_user_data(disp);
    if (!d || !area || !px_map) {
        lv_display_flush_ready(disp);
        return;
    }
    int32_t w = lv_area_get_width(area);
    int32_t h = lv_area_get_height(area);
    if (w <= 0 || h <= 0) {
        lv_display_flush_ready(disp);
        return;
    }
    const uint32_t *src = (const uint32_t *)px_map;

    if (d->hardware && d->fb) {
        for (int32_t row = 0; row < h; row++) {
            int32_t py = (int32_t)area->y1 + row;
            if (py < 0 || (unsigned int)py >= d->height) {
                continue;
            }
            unsigned char *dst =
                d->fb + (unsigned long)py * (unsigned long)d->info.pitch;
            for (int32_t col = 0; col < w; col++) {
                int32_t px = (int32_t)area->x1 + col;
                if (px < 0 || (unsigned int)px >= d->width) {
                    continue;
                }
                uint32_t rgb = src[(unsigned long)row * (unsigned long)w +
                                   (unsigned long)col] &
                                0x00ffffffU;
                if (d->info.bpp == 16U) {
                    uint16_t *line = (uint16_t *)dst;
                    line[px] = lvgl_color16(rgb, d->info.format);
                } else if (d->info.bpp == 24U) {
                    dst[(unsigned long)px * 3UL + 0UL] = (unsigned char)(rgb & 0xffU);
                    dst[(unsigned long)px * 3UL + 1UL] =
                        (unsigned char)((rgb >> 8) & 0xffU);
                    dst[(unsigned long)px * 3UL + 2UL] =
                        (unsigned char)((rgb >> 16) & 0xffU);
                } else {
                    uint32_t *line = (uint32_t *)dst;
                    line[px] = 0xff000000U | rgb;
                }
            }
        }
        int rc = display_flush_rect(d->dev, (unsigned int)area->x1,
                                    (unsigned int)area->y1, (unsigned int)w,
                                    (unsigned int)h);
        if (rc < 0) {
            d->last_error = rc;
        }
    } else if (d->mem_fb) {
        for (int32_t row = 0; row < h; row++) {
            int32_t py = (int32_t)area->y1 + row;
            if (py < 0 || (unsigned int)py >= d->height) {
                continue;
            }
            for (int32_t col = 0; col < w; col++) {
                int32_t px = (int32_t)area->x1 + col;
                if (px < 0 || (unsigned int)px >= d->width) {
                    continue;
                }
                unsigned long dst_index =
                    (unsigned long)py * (unsigned long)d->width +
                    (unsigned long)px;
                if (dst_index < d->mem_pixels) {
                    d->mem_fb[dst_index] =
                        0xff000000U |
                        (src[(unsigned long)row * (unsigned long)w +
                             (unsigned long)col] &
                         0x00ffffffU);
                }
            }
        }
    }
    d->flushes++;
    lv_display_flush_ready(disp);
}

static lv_display_t *lvgl_create_display(oa_lvgl_port_display_t *out,
                                         uint8_t *render_buf,
                                         size_t render_size) {
    if (!out || !render_buf || render_size == 0U ||
        render_size > 0xffffffffUL) {
        return NULL;
    }
    lv_display_t *disp = lv_display_create(out->width, out->height);
    if (!disp) {
        return NULL;
    }
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);
    lv_display_set_user_data(disp, out);
    lv_display_set_buffers(disp, render_buf, NULL, (uint32_t)render_size,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    out->display = disp;
    return disp;
}

int oa_lvgl_mem_display_create(oa_lvgl_port_display_t *out,
                               unsigned int width,
                               unsigned int height,
                               uint32_t *framebuffer,
                               unsigned int pixels,
                               uint8_t *render_buf,
                               size_t render_size) {
    if (!out || !framebuffer || width == 0 || height == 0 ||
        pixels < width * height) {
        return OA_LVGL_EINVAL;
    }
    oa_lvgl_port_init();
    lvgl_zero(out, sizeof(*out));
    out->width = width;
    out->height = height;
    out->mem_fb = framebuffer;
    out->mem_pixels = pixels;
    out->fb = (unsigned char *)framebuffer;
    out->dev = -1;
    out->last_error = 0;
    if (!lvgl_create_display(out, render_buf, render_size)) {
        lvgl_zero(out, sizeof(*out));
        out->dev = -1;
        return OA_LVGL_EINVAL;
    }
    return 0;
}

void oa_lvgl_mem_display_destroy(oa_lvgl_port_display_t *d) {
    if (!d) {
        return;
    }
    if (d->display) {
        lv_display_delete(d->display);
    }
    lvgl_zero(d, sizeof(*d));
    d->dev = -1;
}

int oa_lvgl_display_create(oa_lvgl_port_display_t *out,
                           const char *name,
                           uint8_t *render_buf,
                           size_t render_size) {
    if (!out) {
        return OA_LVGL_EINVAL;
    }
    int dev = display_open(name);
    if (dev < 0) {
        return dev;
    }
    display_info_t info;
    lvgl_zero(&info, sizeof(info));
    int rc = display_info(dev, &info);
    if (rc != 0 || info.width == 0 || info.height == 0 ||
        (info.bpp != 16U && info.bpp != 24U && info.bpp != 32U)) {
        display_close(dev);
        return rc < 0 ? rc : OA_LVGL_EINVAL;
    }
    unsigned long map_size = 0;
    unsigned char *fb = (unsigned char *)display_map(dev, &map_size);
    if (!fb) {
        display_close(dev);
        return OA_LVGL_ENOSYS;
    }
    oa_lvgl_port_init();
    lvgl_zero(out, sizeof(*out));
    out->width = info.width;
    out->height = info.height;
    out->info = info;
    out->fb = fb;
    out->fb_size = map_size;
    out->hardware = 1;
    out->dev = dev;
    if (!lvgl_create_display(out, render_buf, render_size)) {
        display_unmap(dev);
        display_close(dev);
        lvgl_zero(out, sizeof(*out));
        out->dev = -1;
        return OA_LVGL_EINVAL;
    }
    return 0;
}

void oa_lvgl_display_destroy(oa_lvgl_port_display_t *d) {
    if (!d) {
        return;
    }
    if (d->display) {
        lv_display_delete(d->display);
    }
    if (d->hardware && d->dev >= 0) {
        display_unmap(d->dev);
        display_close(d->dev);
    }
    lvgl_zero(d, sizeof(*d));
    d->dev = -1;
}

int oa_lvgl_refresh(oa_lvgl_port_display_t *d) {
    if (!d || !d->display) {
        return OA_LVGL_EINVAL;
    }
    lv_refr_now(d->display);
    return d->last_error;
}

/* ---- Minimal PNG writer (uncompressed deflate stored blocks) ------------ */

static uint32_t png_adler32(uint32_t adler, const unsigned char *data,
                            unsigned long len) {
    uint32_t s1 = adler & 0xffffU;
    uint32_t s2 = (adler >> 16) & 0xffffU;
    for (unsigned long i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % 65521U;
        s2 = (s2 + s1) % 65521U;
    }
    return (s2 << 16) | s1;
}

static void png_put_u32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)((value >> 24) & 0xffU);
    p[1] = (unsigned char)((value >> 16) & 0xffU);
    p[2] = (unsigned char)((value >> 8) & 0xffU);
    p[3] = (unsigned char)(value & 0xffU);
}

static int png_write_all(oa_lvgl_write_fn write, void *ctx,
                         const unsigned char *data, unsigned long len) {
    if (len == 0U) {
        return 0;
    }
    return write(data, len, ctx) == 0 ? 0 : OA_LVGL_EIO;
}

static int png_write_chunk(oa_lvgl_write_fn write, void *ctx,
                           const char type[4], const unsigned char *data,
                           unsigned long len) {
    if (len > 0x7fffffffUL) {
        return OA_LVGL_EINVAL;
    }
    unsigned char header[8];
    png_put_u32(header, (uint32_t)len);
    header[4] = (unsigned char)type[0];
    header[5] = (unsigned char)type[1];
    header[6] = (unsigned char)type[2];
    header[7] = (unsigned char)type[3];
    int rc = png_write_all(write, ctx, header, sizeof(header));
    if (rc != 0) {
        return rc;
    }
    rc = png_write_all(write, ctx, data, len);
    if (rc != 0) {
        return rc;
    }
    /* CRC covers type + data.  Data can be large for IDAT rows; compute in
     * two passes without allocating/copying the whole chunk. */
    uint32_t crc = 0xffffffffU;
    for (int i = 0; i < 4; i++) {
        crc ^= (unsigned char)type[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xedb88320U & (uint32_t)(-(int32_t)(crc & 1U)));
        }
    }
    for (unsigned long i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xedb88320U & (uint32_t)(-(int32_t)(crc & 1U)));
        }
    }
    unsigned char tail[4];
    png_put_u32(tail, ~crc);
    return png_write_all(write, ctx, tail, sizeof(tail));
}

static int screenshot_pixel_rgb(const oa_lvgl_port_display_t *d,
                                unsigned int x, unsigned int y,
                                unsigned char *r, unsigned char *g,
                                unsigned char *b) {
    if (!d->hardware && d->mem_fb) {
        unsigned long index = (unsigned long)y * d->width + x;
        if (index >= d->mem_pixels) {
            return OA_LVGL_EINVAL;
        }
        uint32_t px = d->mem_fb[index];
        *r = (unsigned char)((px >> 16) & 0xffU);
        *g = (unsigned char)((px >> 8) & 0xffU);
        *b = (unsigned char)(px & 0xffU);
        return 0;
    }
    if (!d->fb) {
        return OA_LVGL_EINVAL;
    }
    const unsigned char *row =
        d->fb + (unsigned long)y * (unsigned long)d->info.pitch;
    if (d->info.bpp == 16U) {
        uint16_t px = ((const uint16_t *)row)[x];
        unsigned int rr;
        unsigned int gg;
        unsigned int bb;
        if (d->info.format == OA_DISPLAY_FMT_RGB555) {
            rr = ((px >> 10) & 0x1fU) * 255U / 31U;
            gg = ((px >> 5) & 0x1fU) * 255U / 31U;
            bb = (px & 0x1fU) * 255U / 31U;
        } else if (d->info.format == OA_DISPLAY_FMT_BGR565) {
            unsigned int r5 = px & 0x1fU;
            gg = ((px >> 5) & 0x3fU) * 255U / 63U;
            unsigned int b5 = (px >> 11) & 0x1fU;
            rr = b5 * 255U / 31U;
            bb = r5 * 255U / 31U;
        } else {
            unsigned int r5 = (px >> 11) & 0x1fU;
            gg = ((px >> 5) & 0x3fU) * 255U / 63U;
            unsigned int b5 = px & 0x1fU;
            rr = r5 * 255U / 31U;
            bb = b5 * 255U / 31U;
        }
        *r = (unsigned char)rr;
        *g = (unsigned char)gg;
        *b = (unsigned char)bb;
        return 0;
    }
    if (d->info.bpp == 24U) {
        *b = row[(unsigned long)x * 3UL + 0UL];
        *g = row[(unsigned long)x * 3UL + 1UL];
        *r = row[(unsigned long)x * 3UL + 2UL];
        return 0;
    }
    uint32_t px = ((const uint32_t *)row)[x];
    *r = (unsigned char)((px >> 16) & 0xffU);
    *g = (unsigned char)((px >> 8) & 0xffU);
    *b = (unsigned char)(px & 0xffU);
    return 0;
}

int oa_lvgl_screenshot_png(const oa_lvgl_port_display_t *d,
                           oa_lvgl_write_fn write,
                           void *ctx) {
    if (!d || !write || d->width == 0 || d->height == 0 ||
        d->width > OA_LVGL_PNG_MAX_WIDTH) {
        return OA_LVGL_EINVAL;
    }
    if ((!d->hardware && !d->mem_fb) || (d->hardware && !d->fb)) {
        return OA_LVGL_EINVAL;
    }
    static const unsigned char signature[8] = {0x89, 'P',  'N',  'G',
                                               '\r', '\n', 0x1a, '\n'};
    int rc = png_write_all(write, ctx, signature, sizeof(signature));
    if (rc != 0) {
        return rc;
    }

    unsigned char ihdr[13];
    png_put_u32(ihdr + 0, d->width);
    png_put_u32(ihdr + 4, d->height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 2;  /* color type: RGB */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace */
    rc = png_write_chunk(write, ctx, "IHDR", ihdr, sizeof(ihdr));
    if (rc != 0) {
        return rc;
    }

    /* zlib stream header: CM=8, CINFO=7, FLG=1 (no dict, fastest). */
    static const unsigned char zlib_header[2] = {0x78, 0x01};
    rc = png_write_chunk(write, ctx, "IDAT", zlib_header, sizeof(zlib_header));
    if (rc != 0) {
        return rc;
    }

    uint32_t adler = 1U;
    unsigned long row_bytes = 1UL + 3UL * (unsigned long)d->width;
    for (unsigned int y = 0; y < d->height; y++) {
        int final = (y + 1U == d->height);
        g_png_chunk[0] = (unsigned char)(final ? 0x01 : 0x00);
        g_png_chunk[1] = (unsigned char)(row_bytes & 0xffU);
        g_png_chunk[2] = (unsigned char)((row_bytes >> 8) & 0xffU);
        g_png_chunk[3] = (unsigned char)((~row_bytes) & 0xffU);
        g_png_chunk[4] = (unsigned char)(((~row_bytes) >> 8) & 0xffU);
        g_png_chunk[5] = 0; /* filter type 0 (None) */
        for (unsigned int x = 0; x < d->width; x++) {
            unsigned char r = 0;
            unsigned char g = 0;
            unsigned char b = 0;
            if (screenshot_pixel_rgb(d, x, y, &r, &g, &b) != 0) {
                return OA_LVGL_EINVAL;
            }
            g_png_chunk[6UL + (unsigned long)x * 3UL + 0UL] = r;
            g_png_chunk[6UL + (unsigned long)x * 3UL + 1UL] = g;
            g_png_chunk[6UL + (unsigned long)x * 3UL + 2UL] = b;
        }
        adler = png_adler32(adler, g_png_chunk + 5, row_bytes);
        unsigned long chunk_len = 5UL + row_bytes;
        if (final) {
            png_put_u32(g_png_chunk + chunk_len, adler);
            chunk_len += 4UL;
        }
        rc = png_write_chunk(write, ctx, "IDAT", g_png_chunk, chunk_len);
        if (rc != 0) {
            return rc;
        }
    }

    return png_write_chunk(write, ctx, "IEND", NULL, 0);
}

#endif /* !(__riscv && __riscv_xlen == 32) */
