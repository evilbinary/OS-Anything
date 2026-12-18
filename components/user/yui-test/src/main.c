/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * EL0 verification app for the third-party evilbinary/yui v0.03 port.
 * Renders the declarative demo UI through the libuser/OS-Anything backend,
 * checks layout/pixels/click dispatch and saves a PPM screenshot to /ext2.
 */

#include "libuser.h"
#include "yui_port.h"

static const char *DEMO_JSON =
    "{"
    "\"id\":\"main_window\",\"type\":\"View\",\"position\":[0,0],"
    "\"size\":[320,180],\"layout\":{\"type\":\"absolute\"},"
    "\"style\":{\"bgColor\":\"#0b1930\"},"
    "\"children\":["
    "{\"id\":\"header\",\"type\":\"View\",\"position\":[0,0],\"size\":[320,30],"
    "\"style\":{\"bgColor\":\"#13284a\"}},"
    "{\"id\":\"title\",\"type\":\"Label\",\"position\":[12,6],\"size\":[280,20],"
    "\"text\":\"YUI PORT / OS-ANYTHING\",\"style\":{\"color\":\"#7dd3fc\",\"fontSize\":18}},"
    "{\"id\":\"panel\",\"type\":\"View\",\"position\":[16,40],\"size\":[288,118],"
    "\"style\":{\"bgColor\":\"#16233b\",\"borderColor\":\"#263654\","
    "\"borderWidth\":1,\"borderRadius\":12}},"
    "{\"id\":\"subtitle\",\"type\":\"Label\",\"position\":[30,50],\"size\":[260,20],"
    "\"text\":\"DECLARATIVE JSON UI\",\"style\":{\"color\":\"#edf3ff\",\"fontSize\":16}},"
    "{\"id\":\"meta\",\"type\":\"Label\",\"position\":[30,72],\"size\":[260,18],"
    "\"text\":\"THIRD-PARTY YUI MAIN BRANCH\","
    "\"style\":{\"color\":\"#9fb0cd\",\"fontSize\":14}},"
    "{\"id\":\"progress\",\"type\":\"Progress\",\"position\":[30,94],"
    "\"size\":[260,14],\"value\":72,\"animation\":false,\"showPercentage\":false,"
    "\"style\":{\"bgColor\":\"#1b2e56\",\"fillColor\":\"#65d9a7\",\"borderRadius\":6}},"
    "{\"id\":\"go\",\"type\":\"Button\",\"position\":[30,122],\"size\":[112,24],"
    "\"text\":\"RUN DEMO\",\"style\":{\"bgColor\":\"#2458e6\","
    "\"color\":\"#ffffff\",\"fontSize\":16,\"borderRadius\":6}},"
    "{\"id\":\"badge\",\"type\":\"View\",\"position\":[152,122],\"size\":[72,24],"
    "\"style\":{\"bgColor\":\"#40203a\",\"borderColor\":\"#f39ac6\","
    "\"borderWidth\":1,\"borderRadius\":6}},"
    "{\"id\":\"badge_label\",\"type\":\"Label\",\"position\":[160,127],"
    "\"size\":[56,14],\"text\":\"MOSS\","
    "\"style\":{\"color\":\"#f39ac6\",\"fontSize\":15}},"
    "{\"id\":\"ok\",\"type\":\"View\",\"position\":[234,122],\"size\":[56,24],"
    "\"style\":{\"bgColor\":\"#1b2e56\",\"borderColor\":\"#65d9a7\","
    "\"borderWidth\":1,\"borderRadius\":6}},"
    "{\"id\":\"ok_label\",\"type\":\"Label\",\"position\":[244,127],"
    "\"size\":[36,14],\"text\":\"OK\","
    "\"style\":{\"color\":\"#65d9a7\",\"fontSize\":15}},"
    "{\"id\":\"footer\",\"type\":\"Label\",\"position\":[16,162],\"size\":[280,14],"
    "\"text\":\"RENDERED BY YUI MAIN\","
    "\"style\":{\"color\":\"#5d6b84\",\"fontSize\":14}}"
    "]"
    "}";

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

static void log_num(const char *prefix, long value) {
    oa_puts(prefix);
    oa_put_num(value);
    oa_write(1, "\n", 1);
}

static int clicks = 0;

static void on_click(const char *id, void *user) {
    (void)user;
    if (id && id[0] == 'g' && id[1] == 'o' && id[2] == 0) {
        clicks++;
    }
}

static unsigned long count_rgb(const uint32_t *pixels, int count,
                               uint32_t rgb) {
    unsigned long n = 0;
    for (int i = 0; i < count; i++) {
        if ((pixels[i] & 0x00ffffffU) == rgb) {
            n++;
        }
    }
    return n;
}

int main(void) {
    static uint32_t fb[320 * 180];
    static int clicks_state = 0;
    (void)clicks_state;
    int rc = oa_yui_init_display(DEMO_JSON, 0);
    if (rc == 0) {
        oa_puts("[yui-test] backend display.v1\n");
    } else {
        rc = oa_yui_init(DEMO_JSON, 320, 180, fb, sizeof(fb));
        if (rc != 0) {
            oa_puts("[yui-test] init failed\n");
            return 1;
        }
        oa_puts("[yui-test] backend memory\n");
    }
    oa_puts("[yui-test] render 320x180\n");
    oa_yui_on_click("go", on_click, NULL);
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    oa_yui_layer_rect("go", &x, &y, &w, &h);
    char line[80];
    oa_snprintf(line, sizeof(line), "[yui-test] go rect=%d,%d %dx%d\n", x, y,
                w, h);
    oa_puts(line);

    oa_yui_render();
    unsigned long bg = count_rgb(fb, 320 * 180, 0x0b1930U);
    unsigned long btn = count_rgb(fb, 320 * 180, 0x2458e6U);
    unsigned long fill = count_rgb(fb, 320 * 180, 0x65d9a7U);
    unsigned long cyan = count_rgb(fb, 320 * 180, 0x7dd3fcU);
    if (bg < 1000 || btn < 100 || fill < 100 || cyan < 20) {
        oa_puts("[yui-test] pixels failed\n");
        oa_yui_shutdown();
        return 1;
    }
    oa_puts("[yui-test] pixels ok\n");
    int handled = oa_yui_tap(50, 130);
    if (!handled || clicks != 1) {
        oa_puts("[yui-test] tap failed\n");
        oa_yui_shutdown();
        return 1;
    }
    oa_puts("[yui-test] tap ok id=go\n");
    log_num("[yui-test] checksum=", (long)(oa_yui_checksum() & 0x7fffffffU));

    int fd = (int)oa_open("/ext2/yui-ui.ppm",
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        file_sink_t sink;
        sink.fd = fd;
        sink.bytes = 0;
        rc = oa_yui_screenshot_ppm(oa_file_write, &sink);
        oa_close(fd);
        if (rc != 0) {
            oa_puts("[yui-test] screenshot failed\n");
        } else {
            oa_puts("[yui-test] screenshot /ext2/yui-ui.ppm bytes=");
            oa_put_num((long)sink.bytes);
            oa_write(1, "\n", 1);
        }
    } else {
        oa_puts("[yui-test] screenshot unavailable\n");
    }
    oa_yui_shutdown();
    oa_puts("[yui-test] done\n");
    return 0;
}
