/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Small screen test app.  display_info() provides the framebuffer geometry
 * and physical address; display_map() maps it into this process so the app
 * writes pixels directly, then flushes only the dirty rectangle.  A square
 * bounces across the screen and the measured FPS is printed every timer
 * second on the serial console.
 */

#include "display.h"
#include "mk.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned short u16;

typedef struct {
    char *buf;
    unsigned long len;
    unsigned long max;
} test_line_t;

static void line_putc(test_line_t *line, char c) {
    if (line->len + 1 < line->max) {
        line->buf[line->len++] = c;
    }
}

static void line_puts(test_line_t *line, const char *text) {
    while (*text) {
        line_putc(line, *text++);
    }
}

static void line_put_u(test_line_t *line, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void log_info(const display_info_t *info, unsigned long fb_size) {
    char buf[96];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[display-test] ");
    line_put_u(&line, info->width);
    line_putc(&line, 'x');
    line_put_u(&line, info->height);
    line_puts(&line, " bpp ");
    line_put_u(&line, info->bpp);
    line_puts(&line, " pitch ");
    line_put_u(&line, info->pitch);
    line_puts(&line, " fb ");
    line_put_u(&line, fb_size);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static void log_fps(unsigned long fps, unsigned long frames,
                    unsigned long ticks) {
    char buf[64];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[display-test] fps ");
    line_put_u(&line, fps);
    line_puts(&line, " frames ");
    line_put_u(&line, frames);
    line_puts(&line, " ticks ");
    line_put_u(&line, ticks);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static u16 color16(u32 rgb888, u32 format) {
    u32 r = (rgb888 >> 16) & 0xffU;
    u32 g = (rgb888 >> 8) & 0xffU;
    u32 b = rgb888 & 0xffU;
    if (format == OA_DISPLAY_FMT_RGB555) {
        return (u16)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    }
    if (format == OA_DISPLAY_FMT_BGR565) {
        return (u16)(((b << 8) & 0xf800U) | ((g << 3) & 0x07e0U) |
                     (r >> 3));
    }
    return (u16)(((r << 8) & 0xf800U) | ((g << 3) & 0x07e0U) | (b >> 3));
}

static void draw_rect(u8 *fb, const display_info_t *info, u32 x, u32 y,
                      u32 width, u32 height, u32 rgb888) {
    if (!fb || width == 0 || height == 0 || x >= info->width ||
        y >= info->height) {
        return;
    }
    if (width > info->width - x) {
        width = info->width - x;
    }
    if (height > info->height - y) {
        height = info->height - y;
    }
    if (info->bpp == 16U) {
        u16 pixel = color16(rgb888, info->format);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u16 *row = (u16 *)(fb + (unsigned long)(y + row_index) *
                                        info->pitch);
            for (u32 col = 0; col < width; col++) {
                row[x + col] = pixel;
            }
        }
    } else if (info->bpp == 24U) {
        u8 r = (u8)((rgb888 >> 16) & 0xffU);
        u8 g = (u8)((rgb888 >> 8) & 0xffU);
        u8 b = (u8)(rgb888 & 0xffU);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u8 *row = fb + (unsigned long)(y + row_index) * info->pitch;
            for (u32 col = 0; col < width; col++) {
                u32 px = x + col;
                row[px * 3U] = b;
                row[px * 3U + 1U] = g;
                row[px * 3U + 2U] = r;
            }
        }
    } else {
        u32 pixel = 0xff000000U | (rgb888 & 0x00ffffffU);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u32 *row = (u32 *)(fb + (unsigned long)(y + row_index) *
                                        info->pitch);
            for (u32 col = 0; col < width; col++) {
                row[x + col] = pixel;
            }
        }
    }
}

static int move_axis(int pos, int limit, int *delta) {
    int next = pos + *delta;
    if (next < 0) {
        next = -next;
        *delta = -*delta;
    } else if (next > limit) {
        next = limit - (next - limit);
        *delta = -*delta;
    }
    if (next < 0) {
        next = 0;
    } else if (next > limit) {
        next = limit;
    }
    return next;
}

/* MK_SYS_CLOCK_GET is owned by the clock service; user processes sample
 * the clock through its IPC interface. */
static long display_test_ticks(void) {
    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    return ticks > 0 ? ticks : 0;
}

int main(void) {
    int dev = display_open(0);
    if (dev < 0) {
        mk_console_puts("[display-test] open failed\n");
        mk_exit(1);
        return 1;
    }
    display_info_t info;
    memset(&info, 0, sizeof(info));
    if (display_info(dev, &info) != 0 || info.width == 0 || info.height == 0) {
        mk_console_puts("[display-test] info failed\n");
        display_close(dev);
        mk_exit(1);
        return 1;
    }
    unsigned long fb_size = 0;
    u8 *fb = (u8 *)display_map(dev, &fb_size);
    if (!fb) {
        mk_console_puts("[display-test] map failed\n");
        display_close(dev);
        mk_exit(1);
        return 1;
    }
    log_info(&info, fb_size);

    unsigned int square =
        (info.width < info.height ? info.width : info.height) / 8U;
    if (square < 16U) {
        square = 16U;
    }
    if (square > 128U) {
        square = 128U;
    }
    if (square > info.width) {
        square = info.width;
    }
    if (square > info.height) {
        square = info.height;
    }

    draw_rect(fb, &info, 0, 0, info.width, info.height, 0x000000U);
    if (display_flush(dev) != 0) {
        mk_console_puts("[display-test] clear flush failed\n");
        display_unmap(dev);
        display_close(dev);
        mk_exit(1);
        return 1;
    }
    mk_console_puts("[display-test] move test start\n");

    int limit_x = (int)info.width - (int)square;
    int limit_y = (int)info.height - (int)square;
    int sx = 0;
    int sy = limit_y / 2;
    int dx = 8;
    int dy = 5;
    unsigned long frames = 0;
    long window_start = display_test_ticks();

    for (;;) {
        int nx = move_axis(sx, limit_x, &dx);
        int ny = move_axis(sy, limit_y, &dy);
        draw_rect(fb, &info, (u32)sx, (u32)sy, square, square, 0x000000U);
        draw_rect(fb, &info, (u32)nx, (u32)ny, square, square, 0x00ff00U);
        int min_x = sx < nx ? sx : nx;
        int min_y = sy < ny ? sy : ny;
        int max_x = (sx > nx ? sx : nx) + (int)square;
        int max_y = (sy > ny ? sy : ny) + (int)square;
        if (display_flush_rect(dev, (unsigned int)min_x,
                               (unsigned int)min_y,
                               (unsigned int)(max_x - min_x),
                               (unsigned int)(max_y - min_y)) != 0) {
            mk_console_puts("[display-test] flush_rect failed\n");
            display_unmap(dev);
            display_close(dev);
            mk_exit(1);
            return 1;
        }
        sx = nx;
        sy = ny;
        frames++;

        /* Amortize the clock IPC: sample every 8 frames, still count every
         * frame so the printed FPS covers a full timer second. */
        if ((frames & 7UL) == 0) {
            long now = display_test_ticks();
            long elapsed = now - window_start;
            if (now > 0 && elapsed >= MK_TIMER_HZ) {
                unsigned long fps =
                    frames * (unsigned long)MK_TIMER_HZ /
                    (unsigned long)elapsed;
                log_fps(fps, frames, (unsigned long)elapsed);
                frames = 0;
                window_start = now;
            }
        }
    }
    display_unmap(dev);
    display_close(dev);
    mk_exit(0);
    return 0;
}
