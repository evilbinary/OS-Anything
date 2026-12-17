/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * EL0 display service.  It links the display.v1 user driver (display-bcm2712)
 * directly, owns the display endpoint, paints an initial frame and answers
 * IPC commands for info/fill/flush/set_mode.  No display-specific syscalls are
 * used: the mailbox MMIO page comes from the app MMIO resource mapping, and
 * framebuffer/DMA memory uses the generic mk_map_phys/mk_cache_flush helpers.
 */

#include "display.h"
#include "mk.h"

typedef struct {
    char *buf;
    unsigned long len;
    unsigned long max;
} display_line_t;

static void line_putc(display_line_t *line, char c) {
    if (line->len + 1 < line->max) {
        line->buf[line->len++] = c;
    }
}

static void line_puts(display_line_t *line, const char *text) {
    while (*text) {
        line_putc(line, *text++);
    }
}

static void line_put_u(display_line_t *line, unsigned long value) {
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

static void line_put_hex(display_line_t *line, unsigned long value) {
    static const char hex[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    if (value == 0) {
        line_putc(line, '0');
        return;
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = hex[value & 0xfU];
        value >>= 4;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void display_print_info(const display_info_t *info) {
    char buf[160];
    display_line_t line = {buf, 0, sizeof(buf)};
    line_puts(&line, "[display] bcm2712 hdmi0 ");
    line_put_u(&line, info->width);
    line_putc(&line, 'x');
    line_put_u(&line, info->height);
    line_puts(&line, " bpp ");
    line_put_u(&line, info->bpp);
    line_puts(&line, " pitch ");
    line_put_u(&line, info->pitch);
    line_puts(&line, " fmt ");
    line_put_u(&line, info->format);
    line_puts(&line, " fb 0x");
    line_put_hex(&line, info->fb_phys);
    line_puts(&line, " size 0x");
    line_put_hex(&line, info->fb_size);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);
}

int main(void) {
    mk_msg_t msg;
    display_info_t info;
    memset(&info, 0, sizeof(info));
    int dev = display_open(0);
    int ready = 0;
    if (dev >= 0 && display_info(dev, &info) == 0) {
        ready = 1;
        display_print_info(&info);
        if (display_fill(dev, 0x002060a0U) == 0 && display_flush(dev) == 0) {
            mk_console_puts("[display] bcm2712 fill ok\n");
        } else {
            mk_console_puts("[display] bcm2712 fill failed\n");
        }
        mk_console_puts("[display] microkernel display online\n");
    } else {
        mk_console_puts("[display] microkernel display unavailable\n");
    }
    if (mk_service_register("display", 1, MK_EP_DISPLAY) != 0) {
        mk_console_puts("[display] service register failed\n");
    }
    for (;;) {
        if (mk_ipc_recv(MK_EP_DISPLAY, &msg) < 0) {
            break;
        }
        long result = 0;
        if (msg.label == MK_OP_DISPLAY_INFO) {
            display_info_t cur;
            if (ready && dev >= 0 && display_info(dev, &cur) == 0) {
                msg.words[0] = cur.width;
                msg.words[1] = cur.height;
                msg.words[2] = cur.bpp;
                msg.words[3] = cur.pitch;
                msg.words[4] = cur.format;
                msg.words[5] = cur.fb_phys;
            } else {
                result = -2;
            }
        } else if (msg.label == MK_OP_DISPLAY_FILL) {
            result = ready ? display_fill(dev, (unsigned int)msg.words[0])
                           : -2;
        } else if (msg.label == MK_OP_DISPLAY_FLUSH) {
            result = ready ? display_flush(dev) : -2;
        } else if (msg.label == MK_OP_DISPLAY_SET_MODE) {
            result = ready
                         ? display_set_mode(dev, (unsigned int)msg.words[0],
                                            (unsigned int)msg.words[1],
                                            (unsigned int)msg.words[2])
                         : -2;
            if (result == 0) {
                (void)display_info(dev, &info);
            }
        } else {
            result = -95;
        }
        msg.code = result;
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
