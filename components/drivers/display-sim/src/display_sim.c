/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * User-space simulated display driver.  Applications link this
 * implementation directly (like the hardware display.v1 drivers) and get a
 * local 320x180 ARGB8888 framebuffer without any kernel or POSIX display
 * syscalls.
 */

#include "display.h"
#include "display_ops.h"
#include "display_sim_abi.h"

#include <stdint.h>

#define DISPLAY_SIM_HANDLES 8

static unsigned int *g_fb =
    (unsigned int *)(uintptr_t)DISPLAY_SIM_FB_BASE;
static int g_handles[DISPLAY_SIM_HANDLES];
static unsigned int g_width = DISPLAY_SIM_MAX_WIDTH;
static unsigned int g_height = DISPLAY_SIM_MAX_HEIGHT;
static unsigned int g_pitch = DISPLAY_SIM_MAX_WIDTH * 4U;
static unsigned int g_fb_size =
    DISPLAY_SIM_MAX_WIDTH * DISPLAY_SIM_MAX_HEIGHT * 4U;

static int sim_instance_ok(int instance) {
    return instance == 0;
}

static int sim_handle_ok(int dev) {
    return dev >= 0 && dev < DISPLAY_SIM_HANDLES && g_handles[dev];
}

static int sim_name_ok(const char *name) {
    if (!name || !name[0]) {
        return 1;
    }
    static const char *const names[] = {
        "display", "display0", "display-sim", "fb0", "sim", "sim0", "0",
    };
    for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *a = name;
        const char *b = names[i];
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (*a == 0 && *b == 0) {
            return 1;
        }
    }
    return 0;
}

static int sim_init(int instance) {
    return sim_instance_ok(instance) ? 0 : -22;
}

static int sim_info(int instance, display_info_t *out) {
    if (!sim_instance_ok(instance) || !out) {
        return -22;
    }
    out->width = g_width;
    out->height = g_height;
    out->bpp = DISPLAY_SIM_BPP;
    out->pitch = g_pitch;
    out->format = OA_DISPLAY_FMT_ARGB8888;
    out->fb_phys = (unsigned int)DISPLAY_SIM_FB_BASE;
    out->fb_size = g_fb_size;
    return 0;
}

static int sim_set_mode(int instance, unsigned int width,
                        unsigned int height, unsigned int bpp) {
    if (!sim_instance_ok(instance) || width == 0 || height == 0 ||
        width > DISPLAY_SIM_MAX_WIDTH || height > DISPLAY_SIM_MAX_HEIGHT ||
        bpp != DISPLAY_SIM_BPP) {
        return -22;
    }
    g_width = width;
    g_height = height;
    g_pitch = width * 4U;
    g_fb_size = g_pitch * height;
    return 0;
}

static int sim_fill_rect(int instance, unsigned int x, unsigned int y,
                         unsigned int width, unsigned int height,
                         unsigned int rgb888) {
    if (!sim_instance_ok(instance) || width == 0 || height == 0) {
        return -22;
    }
    if (x >= g_width || y >= g_height) {
        return 0;
    }
    if (width > g_width - x) {
        width = g_width - x;
    }
    if (height > g_height - y) {
        height = g_height - y;
    }
    unsigned int pixel = 0xff000000U | (rgb888 & 0x00ffffffU);
    for (unsigned int row = 0; row < height; row++) {
        unsigned int *dst =
            (unsigned int *)((unsigned char *)g_fb +
                             (unsigned long)(y + row) * g_pitch) +
            x;
        for (unsigned int col = 0; col < width; col++) {
            dst[col] = pixel;
        }
    }
    return 0;
}

static int sim_fill(int instance, unsigned int rgb888) {
    if (!sim_instance_ok(instance)) {
        return -22;
    }
    return sim_fill_rect(0, 0, 0, g_width, g_height, rgb888);
}

static int sim_flush(int instance) {
    return sim_instance_ok(instance) ? 0 : -22;
}

static int sim_flush_rect(int instance, unsigned int x, unsigned int y,
                          unsigned int width, unsigned int height) {
    (void)x;
    (void)y;
    if (!sim_instance_ok(instance) || width == 0 || height == 0) {
        return -22;
    }
    return 0;
}

const oa_display_ops_t display_sim_ops = {
    .init = sim_init,
    .info = sim_info,
    .set_mode = sim_set_mode,
    .fill = sim_fill,
    .fill_rect = sim_fill_rect,
    .flush = sim_flush,
    .flush_rect = sim_flush_rect,
};

int display_open(const char *name) {
    if (!sim_name_ok(name)) {
        return -2;
    }
    for (int i = 0; i < DISPLAY_SIM_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int display_close(int dev) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    g_handles[dev] = 0;
    return 0;
}

int display_info(int dev, display_info_t *out) {
    if (!sim_handle_ok(dev) || !out) {
        return -22;
    }
    return sim_info(0, out);
}

void *display_map(int dev, unsigned long *size) {
    if (!sim_handle_ok(dev)) {
        return 0;
    }
    if (size) {
        *size = g_fb_size;
    }
    return g_fb;
}

int display_unmap(int dev) {
    return sim_handle_ok(dev) ? 0 : -22;
}

int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    return sim_set_mode(0, width, height, bpp);
}

int display_fill(int dev, unsigned int rgb888) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    return sim_fill(0, rgb888);
}

int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    return sim_fill_rect(0, x, y, width, height, rgb888);
}

int display_flush(int dev) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    return sim_flush(0);
}

int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    if (!sim_handle_ok(dev)) {
        return -22;
    }
    return sim_flush_rect(0, x, y, width, height);
}
