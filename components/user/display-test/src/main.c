/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Small screen test app.  It talks to the EL0 display service through the
 * display.v1 IPC client binding (display_open/info/fill/flush), cycles solid
 * colors and logs each step on the serial console.
 */

#include "display.h"
#include "mk.h"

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

static void line_put_hex6(test_line_t *line, unsigned int value) {
    static const char hex[] = "0123456789abcdef";
    for (int shift = 20; shift >= 0; shift -= 4) {
        line_putc(line, hex[(value >> shift) & 0xfU]);
    }
}

static void log_info(const display_info_t *info) {
    char buf[80];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[display-test] ");
    line_put_u(&line, info->width);
    line_putc(&line, 'x');
    line_put_u(&line, info->height);
    line_puts(&line, " bpp ");
    line_put_u(&line, info->bpp);
    line_puts(&line, " pitch ");
    line_put_u(&line, info->pitch);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

static void log_color(unsigned int color, unsigned int step) {
    char buf[48];
    test_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[display-test] ");
    line_put_u(&line, step);
    line_puts(&line, " 0x");
    line_put_hex6(&line, color);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

int main(void) {
    static const unsigned int colors[] = {
        0xff0000U, /* red */
        0x00ff00U, /* green */
        0x0000ffU, /* blue */
        0xffffffU, /* white */
        0x000000U, /* black */
        0xffff00U, /* yellow */
        0x00ffffU, /* cyan */
        0xff00ffU, /* magenta */
        0x002060a0U,
    };

    int dev = display_open(0);
    if (dev < 0) {
        mk_console_puts("[display-test] open failed\n");
        mk_exit(1);
        return 1;
    }
    display_info_t info;
    memset(&info, 0, sizeof(info));
    if (display_info(dev, &info) != 0) {
        mk_console_puts("[display-test] info failed\n");
        display_close(dev);
        mk_exit(1);
        return 1;
    }
    log_info(&info);
    mk_console_puts("[display-test] color cycle start\n");

    unsigned int step = 0;
    for (;;) {
        for (unsigned long i = 0;
             i < sizeof(colors) / sizeof(colors[0]); i++) {
            step++;
            if (display_fill(dev, colors[i]) != 0 ||
                display_flush(dev) != 0) {
                mk_console_puts("[display-test] fill/flush failed\n");
                display_close(dev);
                mk_exit(1);
                return 1;
            }
            log_color(colors[i], step);
            mk_sleep(700);
        }
    }
    display_close(dev);
    mk_exit(0);
    return 0;
}
