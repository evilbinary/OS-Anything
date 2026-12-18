/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Host unit test for the LVGL 9.6.1 port: initializes LVGL through libuser
 * stubs, renders the demo screen into an XRGB8888 surface, validates pixels
 * and writes a PNG screenshot to out/lvgl-preview.png.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "lvgl_demo.h"
#include "lvgl_port.h"

long oa_clock_ms(void) {
    return 1234;
}

int display_open(const char *name) {
    (void)name;
    return -95;
}

int display_close(int dev) {
    (void)dev;
    return -95;
}

int display_info(int dev, display_info_t *out) {
    (void)dev;
    (void)out;
    return -95;
}

void *display_map(int dev, unsigned long *size) {
    (void)dev;
    if (size) {
        *size = 0;
    }
    return NULL;
}

int display_unmap(int dev) {
    (void)dev;
    return -95;
}

int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    (void)dev;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    return -95;
}

static int file_write(const void *data, unsigned long len, void *ctx) {
    FILE *fp = (FILE *)ctx;
    return fwrite(data, 1, (size_t)len, fp) == (size_t)len ? 0 : -1;
}

int main(void) {
    static uint32_t fb[OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT];
    static uint8_t render_buf[OA_LVGL_DEMO_WIDTH * 8U * 4U];
    oa_lvgl_port_display_t disp;

    if (oa_lvgl_port_init() != 0) {
        fprintf(stderr, "[lvgl-test] init failed\n");
        return 1;
    }
    if (oa_lvgl_port_tick_ms() != 1234U) {
        fprintf(stderr, "[lvgl-test] tick mismatch\n");
        return 1;
    }
    int rc = oa_lvgl_mem_display_create(&disp, OA_LVGL_DEMO_WIDTH,
                                        OA_LVGL_DEMO_HEIGHT, fb,
                                        OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT,
                                        render_buf, sizeof(render_buf));
    if (rc != 0) {
        fprintf(stderr, "[lvgl-test] memory display failed: %d\n", rc);
        return 1;
    }
    oa_lvgl_demo_build(disp.display);
    rc = oa_lvgl_refresh(&disp);
    if (rc != 0) {
        fprintf(stderr, "[lvgl-test] refresh failed: %d\n", rc);
        oa_lvgl_mem_display_destroy(&disp);
        return 1;
    }

    unsigned long button_pixels = 0;
    unsigned long fill_pixels = 0;
    unsigned long non_bg_pixels = 0;
    for (unsigned long i = 0; i < OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT; i++) {
        uint32_t rgb = fb[i] & 0x00ffffffU;
        if (rgb == OA_LVGL_DEMO_BUTTON_RGB) {
            button_pixels++;
        }
        if (rgb == OA_LVGL_DEMO_FILL_RGB) {
            fill_pixels++;
        }
        if (rgb != OA_LVGL_DEMO_BG_RGB) {
            non_bg_pixels++;
        }
    }
    uint32_t checksum =
        oa_lvgl_checksum(fb, sizeof(fb));
    printf("[lvgl-test] display %ux%u flushes=%u checksum=%08x\n",
           OA_LVGL_DEMO_WIDTH, OA_LVGL_DEMO_HEIGHT, disp.flushes, checksum);
    if (disp.flushes == 0 || button_pixels < 1000 || fill_pixels < 500 ||
        non_bg_pixels < 10000) {
        fprintf(stderr,
                "[lvgl-test] pixel checks failed: button=%lu fill=%lu nonbg=%lu\n",
                button_pixels, fill_pixels, non_bg_pixels);
        oa_lvgl_mem_display_destroy(&disp);
        return 1;
    }

    const char *path = getenv("OSA_LVGL_SCREENSHOT");
    if (!path || !path[0]) {
        path = "out/lvgl-preview.png";
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[lvgl-test] cannot open screenshot: %s\n", path);
        oa_lvgl_mem_display_destroy(&disp);
        return 1;
    }
    rc = oa_lvgl_screenshot_png(&disp, file_write, fp);
    long size = ftell(fp);
    fclose(fp);
    if (rc != 0 || size < 1000) {
        fprintf(stderr, "[lvgl-test] screenshot failed rc=%d size=%ld\n", rc,
                size);
        oa_lvgl_mem_display_destroy(&disp);
        return 1;
    }
    printf("[lvgl-test] screenshot %s bytes=%ld\n", path, size);
    oa_lvgl_mem_display_destroy(&disp);
    printf("[lvgl-test] done\n");
    return 0;
}
