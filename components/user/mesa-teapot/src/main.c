/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * Mesa freedreno 3D teapot demo rendered into an xclient window.
 */

#include <stdint.h>
#include <string.h>

#include "fs.h"
#include "libuser.h"
#include "mk.h"
#include "oa_mesa.h"
#include "xclient.h"

#define TEAPOT_WINDOW_W 512u
#define TEAPOT_WINDOW_H 512u
#define TEAPOT_RENDER_SIZE 512u
#define TEAPOT_RGBA_BYTES \
    ((unsigned long)TEAPOT_RENDER_SIZE * TEAPOT_RENDER_SIZE * 4UL)

static unsigned char g_rgba[TEAPOT_RGBA_BYTES];

static void teapot_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write(text, strlen(text));
        (void)mk_console_write("\n", 1);
    }
}

static void teapot_logf(const char *a, unsigned int b, const char *c) {
    char line[160];
    oa_snprintf(line, sizeof(line), "%s%u%s", a, b, c);
    teapot_log(line);
}

static void teapot_write_ppm(const char *path) {
    long fd = fs_open(path, FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        return;
    }
    static const char hdr[] = "P6\n" "512 512\n" "255\n";
    (void)fs_write(fd, hdr, sizeof(hdr) - 1);
    unsigned char row[TEAPOT_RENDER_SIZE * 3];
    for (unsigned int y = 0; y < TEAPOT_RENDER_SIZE; y++) {
        const unsigned char *src =
            g_rgba + (unsigned long)y * TEAPOT_RENDER_SIZE * 4UL;
        for (unsigned int x = 0; x < TEAPOT_RENDER_SIZE; x++) {
            row[x * 3 + 0] = src[x * 4 + 0];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 2];
        }
        (void)fs_write(fd, row, sizeof(row));
    }
    (void)fs_close(fd);
}

static int teapot_present(xclient_window_t win) {
    uint8_t *fb = (uint8_t *)xclient_window_framebuffer(win);
    unsigned int bw = xclient_window_buffer_width(win);
    unsigned int bh = xclient_window_buffer_height(win);
    unsigned int stride = xclient_window_stride(win);
    if (!fb || bw == 0 || bh == 0 || stride < bw * 4u) {
        return -22;
    }
    if (bw == TEAPOT_RENDER_SIZE && bh == TEAPOT_RENDER_SIZE &&
        stride == bw * 4u) {
        for (unsigned int y = 0; y < bh; y++) {
            const unsigned char *src =
                g_rgba + (unsigned long)y * TEAPOT_RENDER_SIZE * 4UL;
            uint32_t *dst = (uint32_t *)(fb + (unsigned long)y * stride);
            for (unsigned int x = 0; x < bw; x++) {
                const unsigned char *p = src + x * 4u;
                dst[x] = ((uint32_t)p[3] << 24) |
                         ((uint32_t)p[0] << 16) |
                         ((uint32_t)p[1] << 8) |
                         (uint32_t)p[2];
            }
        }
        return xclient_window_present(win);
    }
    for (unsigned int y = 0; y < bh; y++) {
        uint8_t *dst = fb + (unsigned long)y * stride;
        unsigned int sy = (unsigned int)(((uint64_t)y *
                                          TEAPOT_RENDER_SIZE) / bh);
        const unsigned char *src =
            g_rgba + (unsigned long)sy * TEAPOT_RENDER_SIZE * 4UL;
        for (unsigned int x = 0; x < bw; x++) {
            unsigned int sx = (unsigned int)(((uint64_t)x *
                                              TEAPOT_RENDER_SIZE) / bw);
            const unsigned char *p = src + sx * 4u;
            uint32_t argb =
                ((uint32_t)p[3] << 24) |
                ((uint32_t)p[0] << 16) |
                ((uint32_t)p[1] << 8) |
                (uint32_t)p[2];
            memcpy(dst + (unsigned long)x * 4u, &argb, sizeof(argb));
        }
    }
    return xclient_window_present(win);
}

int main(void) {
    if (xclient_connect() != 0) {
        teapot_log("[mesa-teapot] xclient connect failed\n");
        return 1;
    }
    xclient_display_info_t dinfo;
    memset(&dinfo, 0, sizeof(dinfo));
    if (xclient_display_info(&dinfo) != 0 ||
        dinfo.logical_w == 0 || dinfo.logical_h == 0) {
        dinfo.logical_w = 1024;
        dinfo.logical_h = 768;
    }
    int wx = dinfo.logical_w > TEAPOT_WINDOW_W
                 ? (int)((dinfo.logical_w - TEAPOT_WINDOW_W) / 2)
                 : 0;
    int wy = dinfo.logical_h > TEAPOT_WINDOW_H
                 ? (int)((dinfo.logical_h - TEAPOT_WINDOW_H) / 2)
                 : 0;
    xclient_window_t win = 0;
    for (int attempt = 0; attempt < 200 && win == 0; attempt++) {
        win = xclient_window_create(wx, wy, TEAPOT_WINDOW_W, TEAPOT_WINDOW_H,
                                    "TEAPOT");
        if (win == 0) {
            mk_sleep_ticks(5);
        }
    }
    if (win == 0) {
        teapot_log("[mesa-teapot] window create failed\n");
        return 1;
    }
    teapot_log("[mesa-teapot] window ready\n");

    oa_mesa_teapot_t *teapot =
        oa_mesa_teapot_create(TEAPOT_RENDER_SIZE, TEAPOT_RENDER_SIZE);
    if (!teapot) {
        teapot_log("[mesa-teapot] GPU renderer init failed\n");
        (void)xclient_window_destroy(win);
        return 1;
    }
    teapot_logf("[mesa-teapot] ready render=", TEAPOT_RENDER_SIZE, "x512");

    long start_ms = oa_clock_ms();
    unsigned int frames = 0;
    int logged_first = 0;
    int close_requested = 0;
    for (;;) {
        xclient_event_t ev;
        while (xclient_poll_event(win, &ev) > 0) {
            if (ev.type == XCLIENT_EVENT_CLOSE) {
                close_requested = 1;
            }
        }
        if (close_requested) {
            break;
        }
        long now_ms = oa_clock_ms();
        unsigned long elapsed =
            (now_ms >= 0 && start_ms >= 0) ? (unsigned long)(now_ms - start_ms)
                                           : (unsigned long)frames * 16UL;
        float yaw = (float)((elapsed % 20000UL) * 360UL) / 20000.0f;
        int rc = oa_mesa_teapot_render(teapot, yaw, g_rgba, sizeof(g_rgba));
        if (rc != 0) {
            teapot_log("[mesa-teapot] render failed; reopening GPU\n");
            oa_mesa_teapot_destroy(teapot);
            teapot = NULL;
            mk_sleep_ticks(200);
            teapot = oa_mesa_teapot_create(TEAPOT_RENDER_SIZE,
                                           TEAPOT_RENDER_SIZE);
            if (!teapot) {
                mk_sleep_ticks(200);
                continue;
            }
            continue;
        }
        int present_rc = teapot_present(win);
        if (present_rc != 0) {
            teapot_log("[mesa-teapot] present failed\n");
        }
        if (!logged_first) {
            logged_first = 1;
            teapot_write_ppm("/fat/TEAPOT.PPM");
            (void)xclient_window_screenshot(win, "/fat/TEAPOT_WIN.PNG");
            (void)xclient_screen_screenshot("/fat/TEAPOT_SCREEN.PNG");
        }
        frames++;
        if (frames == 1 || (frames % 300u) == 0) {
            char line[96];
            oa_snprintf(line, sizeof(line),
                        "[mesa-teapot] frames=%u yaw=%d\n",
                        frames, (int)(yaw + 0.5f));
            teapot_log(line);
        }
        mk_sleep_ticks(16);
    }
    oa_mesa_teapot_destroy(teapot);
    (void)xclient_window_destroy(win);
    xclient_disconnect();
    teapot_log("[mesa-teapot] closed\n");
    return 0;
}
