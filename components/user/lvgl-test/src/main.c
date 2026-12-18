/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * EL0 LVGL 9.6.1 port test and screenshot sample.  Uses display.v1 when a
 * display service is available, otherwise renders into a RAM XRGB8888
 * surface, validates the result, and saves a PNG screenshot under /ext2.
 */

#include "libuser.h"
#include "lvgl_demo.h"
#include "lvgl_port.h"

typedef struct {
    int fd;
    unsigned long bytes;
} file_sink_t;

static int oa_file_write(const void *data, unsigned long len, void *ctx) {
    file_sink_t *sink = (file_sink_t *)ctx;
    const unsigned char *p = (const unsigned char *)data;
    unsigned long done = 0;
    while (done < len) {
        long n = oa_write(sink->fd, p + done, len - done);
        if (n <= 0) {
            return -1;
        }
        done += (unsigned long)n;
        sink->bytes += (unsigned long)n;
    }
    return 0;
}

static void log_u32(const char *label, uint32_t value) {
    oa_puts(label);
    oa_put_num((long)value);
    oa_write(1, "\n", 1);
}

static unsigned long count_rgb(const uint32_t *fb, unsigned long pixels,
                               uint32_t rgb) {
    unsigned long count = 0;
    for (unsigned long i = 0; i < pixels; i++) {
        if ((fb[i] & 0x00ffffffU) == rgb) {
            count++;
        }
    }
    return count;
}

int main(void) {
    static uint32_t fb[OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT];
    static uint8_t render_buf[OA_LVGL_DEMO_WIDTH * 8U * 4U];
    oa_lvgl_port_display_t disp;

    if (oa_lvgl_port_init() != 0) {
        oa_puts("[lvgl-test] init failed\n");
        return 1;
    }

    int rc = oa_lvgl_display_create(&disp, 0, render_buf, sizeof(render_buf));
    if (rc == 0) {
        oa_puts("[lvgl-test] backend display.v1\n");
    } else {
        rc = oa_lvgl_mem_display_create(
            &disp, OA_LVGL_DEMO_WIDTH, OA_LVGL_DEMO_HEIGHT, fb,
            OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT, render_buf,
            sizeof(render_buf));
        if (rc != 0) {
            oa_puts("[lvgl-test] display create failed\n");
            return 1;
        }
        oa_puts("[lvgl-test] backend memory\n");
    }

    oa_lvgl_demo_build(disp.display);
    rc = oa_lvgl_refresh(&disp);
    if (rc != 0) {
        oa_puts("[lvgl-test] refresh failed\n");
        if (disp.hardware) {
            oa_lvgl_display_destroy(&disp);
        } else {
            oa_lvgl_mem_display_destroy(&disp);
        }
        return 1;
    }

    unsigned long pixels = OA_LVGL_DEMO_WIDTH * OA_LVGL_DEMO_HEIGHT;
    const uint32_t *view = disp.mem_fb ? disp.mem_fb : (const uint32_t *)disp.fb;
    unsigned long button_pixels =
        count_rgb(view, pixels, OA_LVGL_DEMO_BUTTON_RGB);
    unsigned long fill_pixels = count_rgb(view, pixels, OA_LVGL_DEMO_FILL_RGB);
    uint32_t checksum = oa_lvgl_checksum(view, pixels * sizeof(uint32_t));

    oa_puts("[lvgl-test] display 320x180 flushes=");
    oa_put_num((long)disp.flushes);
    oa_write(1, "\n", 1);
    log_u32("[lvgl-test] checksum=", checksum);
    if (disp.flushes == 0 || button_pixels < 1000 || fill_pixels < 500) {
        oa_puts("[lvgl-test] pixel checks failed\n");
        if (disp.hardware) {
            oa_lvgl_display_destroy(&disp);
        } else {
            oa_lvgl_mem_display_destroy(&disp);
        }
        return 1;
    }
    oa_puts("[lvgl-test] pixels ok\n");

    int fd = (int)oa_open("/ext2/lvgl-ui.png",
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        file_sink_t sink;
        sink.fd = fd;
        sink.bytes = 0;
        rc = oa_lvgl_screenshot_png(&disp, oa_file_write, &sink);
        oa_close(fd);
        if (rc != 0) {
            oa_puts("[lvgl-test] screenshot failed\n");
        } else {
            oa_puts("[lvgl-test] screenshot /ext2/lvgl-ui.png bytes=");
            oa_put_num((long)sink.bytes);
            oa_write(1, "\n", 1);
        }
    } else {
        oa_puts("[lvgl-test] screenshot unavailable\n");
    }

    if (disp.hardware) {
        oa_lvgl_display_destroy(&disp);
    } else {
        oa_lvgl_mem_display_destroy(&disp);
    }
    oa_puts("[lvgl-test] done\n");
    return 0;
}
