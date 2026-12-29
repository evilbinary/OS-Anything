/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Host unit test for the third-party evilbinary/yui v0.03 port:
 * parses declarative JSON with the upstream Layer/component pipeline,
 * renders into an XRGB8888 framebuffer, validates layout/pixels/click and
 * writes a PPM preview to out/yui-preview.ppm.
 */

#include <stdio.h>
#include <string.h>

#include "display.h"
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

long oa_clock_ms(void) {
    return 1234;
}

int oa_user_home_path(char *out, unsigned long cap, const char *file) {
    (void)file;
    if (out && cap) {
        out[0] = '\0';
    }
    return -1;
}

long oa_ps(char *buf, unsigned long len) {
    if (buf && len) {
        buf[0] = '\0';
    }
    return 0;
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

int display_flush(int dev) {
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

static int clicks = 0;

static void on_click(const char *id, void *user) {
    (void)user;
    if (strcmp(id, "go") == 0) {
        clicks++;
    }
}

static int ppm_write(const void *data, unsigned long len, void *ctx) {
    FILE *fp = (FILE *)ctx;
    return fwrite(data, 1, (size_t)len, fp) == (size_t)len ? 0 : -1;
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
    int rc = oa_yui_init(DEMO_JSON, 320, 180, fb, sizeof(fb));
    if (rc != 0) {
        fprintf(stderr, "[yui-test] init failed rc=%d\n", rc);
        return 1;
    }
    rc = oa_yui_on_click("go", on_click, NULL);
    if (rc != 0) {
        fprintf(stderr, "[yui-test] click register failed rc=%d\n", rc);
        oa_yui_shutdown();
        return 1;
    }
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    if (oa_yui_layer_rect("go", &x, &y, &w, &h) != 0 || x != 30 || y != 122 ||
        w != 112 || h != 24) {
        fprintf(stderr, "[yui-test] go rect=%d,%d %dx%d\n", x, y, w, h);
        oa_yui_shutdown();
        return 1;
    }
    oa_yui_render();
    int handled = oa_yui_tap(50, 130);
    unsigned long bg = count_rgb(fb, 320 * 180, 0x0b1930U);
    unsigned long btn = count_rgb(fb, 320 * 180, 0x2458e6U);
    unsigned long fill = count_rgb(fb, 320 * 180, 0x65d9a7U);
    unsigned long cyan = count_rgb(fb, 320 * 180, 0x7dd3fcU);
    uint32_t checksum = oa_yui_checksum();
    printf("[yui-test] go rect=%d,%d %dx%d\n", x, y, w, h);
    printf("[yui-test] pixels bg=%lu btn=%lu fill=%lu cyan=%lu\n", bg, btn,
           fill, cyan);
    printf("[yui-test] tap handled=%d clicks=%d checksum=%08x\n", handled,
           clicks, checksum);
    if (!handled || clicks != 1 || bg < 1000 || btn < 100 || fill < 100 ||
        cyan < 20) {
        fprintf(stderr, "[yui-test] validation failed\n");
        oa_yui_shutdown();
        return 1;
    }
    FILE *fp = fopen("out/yui-preview.ppm", "wb");
    if (!fp) {
        fprintf(stderr, "[yui-test] cannot open preview\n");
        oa_yui_shutdown();
        return 1;
    }
    rc = oa_yui_screenshot_ppm(ppm_write, fp);
    long size = ftell(fp);
    fclose(fp);
    if (rc != 0 || size < 1000) {
        fprintf(stderr, "[yui-test] screenshot failed rc=%d size=%ld\n", rc,
                size);
        oa_yui_shutdown();
        return 1;
    }
    printf("[yui-test] preview out/yui-preview.ppm bytes=%ld\n", size);
    oa_yui_shutdown();
    printf("[yui-test] done\n");
    return 0;
}
