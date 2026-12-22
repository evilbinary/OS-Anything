/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * ewokos-desktop libuser/display.v1 backend and PPM screenshot writer.
 */

#include "desk_port.h"

#include <string.h>

#include "dui/font.h"
#include "dui/theme.h"

#define OA_DESKTOP_ENOSYS (-95)
#define OA_DESKTOP_EINVAL (-22)
#define OA_DESKTOP_EIO (-5)

#if defined(__ELF__) && defined(__aarch64__)
/* libdui's circle SDF calls sqrtf().  EL0 images link no libm and clang with
 * -fno-builtin lowers __builtin_sqrtf to a sqrtf call; provide the native
 * single-precision instruction directly. */
__attribute__((__weak__)) float sqrtf(float x) {
    float out;
    __asm__("fsqrt %s0, %s1" : "=w"(out) : "w"(x));
    return out;
}
#endif

static void desktop_zero(void *dst, size_t len) {
    memset(dst, 0, len);
}

int oa_desktop_port_init(void) {
    (void)dui_font_init();
    dui_theme_load_default();
    return 0;
}

int oa_desktop_mem_display_create(oa_desktop_display_t *out,
                                  unsigned int width, unsigned int height,
                                  uint32_t *framebuffer,
                                  unsigned int pixels) {
    if (!out || !framebuffer || width == 0 || height == 0 ||
        (unsigned long)width * (unsigned long)height > (unsigned long)pixels) {
        return OA_DESKTOP_EINVAL;
    }
    desktop_zero(out, sizeof(*out));
    out->width = width;
    out->height = height;
    out->mem_fb = framebuffer;
    out->mem_pixels = pixels;
    out->fb = (unsigned char *)framebuffer;
    out->fb_size = (unsigned long)pixels * 4UL;
    out->dev = -1;
    out->hardware = 0;
    out->last_error = 0;
    gfx_init(&out->gfx, framebuffer, width, height, width * 4U);
    return 0;
}

void oa_desktop_mem_display_destroy(oa_desktop_display_t *d) {
    if (!d) {
        return;
    }
    desktop_zero(d, sizeof(*d));
    d->dev = -1;
}

int oa_desktop_display_create(oa_desktop_display_t *out, const char *name) {
    if (!out) {
        return OA_DESKTOP_EINVAL;
    }
    int dev = display_open(name);
    if (dev < 0) {
        return dev;
    }
    display_info_t info;
    desktop_zero(&info, sizeof(info));
    int rc = display_info(dev, &info);
    if (rc != 0 || info.width == 0 || info.height == 0 || info.bpp != 32U ||
        info.pitch < info.width * 4U) {
        display_close(dev);
        return rc < 0 ? rc : OA_DESKTOP_ENOSYS;
    }
    unsigned long map_size = 0;
    void *fb = display_map(dev, &map_size);
    if (!fb) {
        display_close(dev);
        return OA_DESKTOP_ENOSYS;
    }
    desktop_zero(out, sizeof(*out));
    out->width = info.width;
    out->height = info.height;
    out->info = info;
    out->fb = (unsigned char *)fb;
    out->fb_size = map_size;
    out->hardware = 1;
    out->dev = dev;
    out->last_error = 0;
    gfx_init(&out->gfx, fb, info.width, info.height, info.pitch);
    return 0;
}

void oa_desktop_display_destroy(oa_desktop_display_t *d) {
    if (!d) {
        return;
    }
    if (d->hardware && d->dev >= 0) {
        display_unmap(d->dev);
        display_close(d->dev);
    }
    desktop_zero(d, sizeof(*d));
    d->dev = -1;
}

int oa_desktop_refresh(oa_desktop_display_t *d) {
    if (!d || !d->gfx.px) {
        return OA_DESKTOP_EINVAL;
    }
    if (d->hardware && d->dev >= 0) {
        int rc = display_flush_rect(d->dev, 0, 0, d->width, d->height);
        if (rc < 0) {
            d->last_error = rc;
            rc = display_flush(d->dev);
            if (rc < 0) {
                d->last_error = rc;
            }
        }
    }
    d->flushes++;
    return d->last_error;
}

uint32_t oa_desktop_checksum(const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < len; i++) {
        hash ^= (uint32_t)p[i];
        hash *= 16777619U;
    }
    return hash;
}

static int ppm_write(oa_desktop_write_fn write, void *ctx,
                     const void *data, unsigned long len) {
    if (len == 0) {
        return 0;
    }
    return write && write(data, len, ctx) == 0 ? 0 : OA_DESKTOP_EIO;
}

int oa_desktop_screenshot_ppm(const oa_desktop_display_t *d,
                              oa_desktop_write_fn write, void *ctx) {
    if (!d || !write || !d->gfx.px || d->width == 0 || d->height == 0) {
        return OA_DESKTOP_EINVAL;
    }
    char header[64];
    int n = 0;
    /* Avoid float printf on the freestanding printf subset. */
    const char *p6 = "P6\n";
    int hlen = 0;
    while (p6[hlen]) {
        header[hlen] = p6[hlen];
        hlen++;
    }
    char num[16];
    unsigned int wv = d->width;
    int nd = 0;
    do {
        num[nd++] = (char)('0' + (wv % 10U));
        wv /= 10U;
    } while (wv > 0U);
    while (nd > 0) {
        header[hlen++] = num[--nd];
    }
    header[hlen++] = ' ';
    unsigned int hv = d->height;
    nd = 0;
    do {
        num[nd++] = (char)('0' + (hv % 10U));
        hv /= 10U;
    } while (hv > 0U);
    while (nd > 0) {
        header[hlen++] = num[--nd];
    }
    header[hlen++] = '\n';
    header[hlen++] = '2';
    header[hlen++] = '5';
    header[hlen++] = '5';
    header[hlen++] = '\n';
    n = hlen;
    int rc = ppm_write(write, ctx, header, (unsigned long)n);
    if (rc != 0) {
        return rc;
    }
    unsigned char row[3 * 512];
    for (unsigned int y = 0; y < d->height; y++) {
        const uint32_t *src =
            d->gfx.px + (unsigned long)y * (unsigned long)d->gfx.stride_px;
        for (unsigned int x0 = 0; x0 < d->width; x0 += 512U) {
            unsigned int count = d->width - x0;
            if (count > 512U) {
                count = 512U;
            }
            for (unsigned int i = 0; i < count; i++) {
                uint32_t px = src[x0 + i];
                row[i * 3U + 0U] = (unsigned char)((px >> 16) & 0xffU);
                row[i * 3U + 1U] = (unsigned char)((px >> 8) & 0xffU);
                row[i * 3U + 2U] = (unsigned char)(px & 0xffU);
            }
            rc = ppm_write(write, ctx, row, (unsigned long)count * 3UL);
            if (rc != 0) {
                return rc;
            }
        }
    }
    return 0;
}
