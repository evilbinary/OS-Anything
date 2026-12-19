/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-CAM serial shell application.  Commands are line based over UART0:
 *   help
 *   snap
 *   info
 *   colorbar on|off
 */

#include <stdint.h>

#include "camera.h"
#include "serial.h"
#include "string.h"

#define LINE_MAX 96

static char s_line[LINE_MAX];
static unsigned int s_line_len;
static int s_ignore_lf;

static int streq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca + ('a' - 'A'));
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb + ('a' - 'A'));
        }
        if (ca != cb) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

static void prompt(void) {
    serial_puts("cam> ");
}

static int tokenize(char *line, char **argv, int max_args) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
    }
    return argc;
}

static void emit_base64(const uint8_t *data, size_t len) {
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned int col = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) {
            v |= (uint32_t)data[i + 1] << 8;
        }
        if (i + 2 < len) {
            v |= (uint32_t)data[i + 2];
        }
        char out[4];
        out[0] = table[(v >> 18) & 0x3f];
        out[1] = table[(v >> 12) & 0x3f];
        out[2] = (i + 1 < len) ? table[(v >> 6) & 0x3f] : '=';
        out[3] = (i + 2 < len) ? table[v & 0x3f] : '=';
        for (int j = 0; j < 4; j++) {
            serial_putc(out[j]);
        }
        col += 4;
        if (col >= 76) {
            serial_putc('\n');
            col = 0;
        }
    }
    if (col != 0) {
        serial_putc('\n');
    }
}

static void cmd_snap(void) {
    serial_puts("[camera] capture begin\n");
    int rc = camera_ov2640_capture();
    if (rc != 0) {
        serial_puts("[camera] capture failed rc=");
        serial_putu((unsigned long long)(-rc));
        serial_putc('\n');
        return;
    }
    size_t len = 0;
    const uint8_t *buf = camera_ov2640_framebuffer(&len);
    if (!buf || len == 0) {
        serial_puts("[camera] empty frame\n");
        return;
    }
    serial_puts("[camera] jpeg begin size=");
    serial_putu((unsigned long long)len);
    serial_putc('\n');
    emit_base64(buf, len);
    serial_puts("[camera] jpeg end\n");
}

static void cmd_info(void) {
    camera_status_t st;
    camera_ov2640_status(&st);
    serial_puts("ready=");
    serial_putu((unsigned long long)st.ready);
    serial_puts(" pid=0x");
    serial_puthex((unsigned long long)st.sensor_pid);
    serial_puts(" size=");
    serial_putu((unsigned long long)st.width);
    serial_putc('x');
    serial_putu((unsigned long long)st.height);
    serial_puts(" last_jpeg=");
    serial_putu((unsigned long long)st.jpeg_size);
    serial_putc('\n');
}

static void execute(void) {
    serial_putc('\n');
    s_line[s_line_len] = '\0';
    char *argv[4];
    int argc = tokenize(s_line, argv, 4);
    if (argc > 0) {
        if (streq_ci(argv[0], "help") || streq_ci(argv[0], "?")) {
            serial_puts("commands:\n"
                        "  help\n"
                        "  snap\n"
                        "  info\n"
                        "  colorbar on|off\n");
        } else if (streq_ci(argv[0], "snap") ||
                   streq_ci(argv[0], "capture")) {
            cmd_snap();
        } else if (streq_ci(argv[0], "info")) {
            cmd_info();
        } else if (streq_ci(argv[0], "colorbar")) {
            int on = argc >= 2 && streq_ci(argv[1], "on");
            if (camera_ov2640_set_colorbar(on) == 0) {
                serial_puts("colorbar: ");
                serial_puts(on ? "on\n" : "off\n");
            } else {
                serial_puts("err: colorbar failed\n");
            }
        } else {
            serial_puts("err: unknown command (type help)\n");
        }
    }
    s_line_len = 0;
    prompt();
}

static void feed(int c) {
    if (c == '\r') {
        s_ignore_lf = 1;
        execute();
        return;
    }
    if (c == '\n') {
        if (s_ignore_lf) {
            s_ignore_lf = 0;
            return;
        }
        execute();
        return;
    }
    s_ignore_lf = 0;
    if (c == '\b' || c == 127) {
        if (s_line_len > 0) {
            s_line_len--;
            serial_puts("\b \b");
        }
        return;
    }
    if (c < 32 || c > 126) {
        return;
    }
    if (s_line_len + 1U < LINE_MAX) {
        s_line[s_line_len++] = (char)c;
        serial_putc((char)c);
    }
}

int oa_app_start(void) {
    serial_puts("[camera] app online\n");
    s_line_len = 0;
    s_ignore_lf = 0;
    prompt();
    for (;;) {
        int c = serial_getc();
        if (c >= 0) {
            feed(c);
        }
    }
    return 0;
}
