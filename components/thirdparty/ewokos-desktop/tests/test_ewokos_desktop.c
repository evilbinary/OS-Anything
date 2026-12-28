/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host unit test for the third-party purefactory/ewokos-desktop port:
 * validates the Desk Protocol geometry/wire helpers, libdui theme tokens and
 * SDF drawing fallback, the 8x16 font shim, and the OS-Anything desktop demo
 * renderer + PPM screenshot writer.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#endif

#include "desk/desk.h"
#include "desk/theme.h"
#include "desk_port.h"
#include "dui/dui_draw.h"
#include "dui/font.h"
#include "dui/theme.h"
#include "gfx.h"

/* ---- display.v1 host stubs ---------------------------------------------- */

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

int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    (void)dev;
    (void)width;
    (void)height;
    (void)bpp;
    return -95;
}

int display_fill(int dev, unsigned int rgb888) {
    (void)dev;
    (void)rgb888;
    return -95;
}

int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    (void)dev;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    (void)rgb888;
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

/* ---- tiny check framework ----------------------------------------------- */

static int g_pass;
static int g_fail;

#define CHECK(cond) do { \
    if (cond) { \
        g_pass++; \
    } else { \
        g_fail++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

static unsigned long count_color(const uint32_t *fb, unsigned long pixels,
                                 uint32_t color) {
    unsigned long n = 0;
    uint32_t want = color & 0x00FFFFFFU;
    for (unsigned long i = 0; i < pixels; i++) {
        if ((fb[i] & 0x00FFFFFFU) == want) {
            n++;
        }
    }
    return n;
}

/* ---- upstream Desk Protocol checks -------------------------------------- */

static void test_protocol(void) {
    desk_rect_t a = {0, 0, 100, 50};
    desk_rect_t b = {50, 25, 100, 50};
    desk_rect_t out;
    CHECK(desk_rect_intersect(&a, &b, &out));
    CHECK(out.x == 50 && out.y == 25 && out.w == 50 && out.h == 25);
    desk_rect_union(&a, &b, &out);
    CHECK(out.x == 0 && out.y == 0 && out.w == 150 && out.h == 75);

    desk_shape_t round_shape;
    memset(&round_shape, 0, sizeof(round_shape));
    round_shape.type = DESK_SHAPE_ROUND;
    round_shape.radius = 120;
    round_shape.corner[0] = round_shape.corner[1] = -1;
    round_shape.corner[2] = round_shape.corner[3] = -1;
    round_shape.safe_inset[0] = round_shape.safe_inset[1] = -1;
    round_shape.safe_inset[2] = round_shape.safe_inset[3] = -1;
    round_shape.center_x = round_shape.center_y = -1;
    CHECK(desk_shape_contains(&round_shape, 240, 240, 120, 120));
    CHECK(!desk_shape_contains(&round_shape, 240, 240, 0, 0));
    desk_rect_t safe;
    desk_shape_safe_rect(&round_shape, 240, 240, &safe);
    CHECK(safe.x == 36 && safe.y == 36 && safe.w == 169 && safe.h == 169);
    desk_rect_t din[2] = {{0, 0, 240, 240}, {0, 0, 10, 10}};
    desk_rect_t dout[2];
    int32_t dn = desk_shape_damage_clip(&round_shape, 240, 240, din, 2, dout,
                                        2);
    CHECK(dn == 1 && dout[0].w == 240 && dout[0].h == 240);

    /* Wire validation for a HELLO request. */
    unsigned char msg[DESK_MAX_MSG_SIZE];
    memset(msg, 0, sizeof(msg));
    uint32_t total = (uint32_t)(DESK_MSG_HEADER_SIZE + sizeof(desk_req_hello_t));
    total = (total + 7U) & ~7U;
    desk_msg_hdr_init((desk_msg_hdr_t *)msg, DESK_REQ_HELLO, 7, total);
    CHECK(desk_msg_validate(msg, total) == DESK_OK);
    CHECK(desk_msg_validate(msg, total - 8) != DESK_OK);
    CHECK(desk_version_compatible(DESK_VERSION, DESK_VERSION_V1_0));
    CHECK(desk_version_negotiate(DESK_VERSION_V1_1, DESK_VERSION_V1_0) ==
          DESK_VERSION_V1_0);
    CHECK(desk_caps_have(DESK_CAP_ALL_V11, DESK_CAP_SUBSURFACE));
    CHECK(desk_utf8_truncate_len("abc", 3) == 3);

    /* Event ring layout helpers from desk/transport.h. */
    static unsigned char ring[DESK_EVT_RING_BYTES(DESK_EVT_RING_MIN_SLOTS)];
    memset(ring, 0, sizeof(ring));
    desk_evt_ring_hdr_t *hdr = (desk_evt_ring_hdr_t *)ring;
    hdr->magic = DESK_EVT_RING_MAGIC;
    hdr->version = DESK_VERSION;
    hdr->slot_count = DESK_EVT_RING_MIN_SLOTS;
    hdr->slot_size = DESK_EVENT_MAX_SIZE;
    CHECK(desk_evt_ring_check(hdr, (uint32_t)sizeof(ring)) == 0);
    CHECK(desk_evt_ring_pending(hdr) == 0);
    desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.hdr.type = DESK_EVT_POINTER_MOTION;
    memcpy(desk_evt_ring_slot(hdr, 0), &ev, sizeof(ev));
    hdr->head = 1;
    desk_event_t got;
    CHECK(desk_evt_ring_pop(hdr, &got));
    CHECK(got.hdr.type == DESK_EVT_POINTER_MOTION);
    CHECK(desk_evt_ring_pending(hdr) == 0);
}

/* ---- host filesystem helpers ------------------------------------------- */

#if defined(_WIN32)
static int test_mkdir(const char *path) {
    return _mkdir(path);
}

static int test_rmdir(const char *path) {
    return _rmdir(path);
}

static int test_setenv(const char *name, const char *value) {
    return _putenv_s(name, value);
}

static void test_unsetenv(const char *name) {
    (void)_putenv_s(name, "");
}

static const char *test_temp_root(void) {
    const char *tmp = getenv("TEMP");
    if (!tmp || !tmp[0]) {
        tmp = getenv("TMP");
    }
    return (tmp && tmp[0]) ? tmp : ".";
}
#else
static int test_mkdir(const char *path) {
    return mkdir(path, 0700);
}

static int test_rmdir(const char *path) {
    return rmdir(path);
}

static int test_setenv(const char *name, const char *value) {
    return setenv(name, value, 1);
}

static void test_unsetenv(const char *name) {
    unsetenv(name);
}

static const char *test_temp_root(void) {
    return "/tmp";
}
#endif

/* ---- theme/file/draw/font checks ---------------------------------------- */

static void test_theme_and_draw(void) {
    CHECK(oa_desktop_port_init() == 0);
    CHECK(strcmp(dui_theme_name(), "macos-light") == 0);
    CHECK(dui_theme_color(T_TOK_ACCENT) == 0xFF6EA8FFU);
    CHECK(dui_theme_px(T_TOK_TITLE_H) == 38);
    CHECK(dui_theme_px("--shell-dock-height") == 72);
    CHECK(dui_theme_has("--color-accent"));
    CHECK(dui_theme_color("--does-not-exist") == 0);

    /* Exercise the patched host file loader + DUI_THEME_DIR override. */
    char dir[160];
    char path[220];
    snprintf(dir, sizeof(dir), "%s/osa_edesk_%ld", test_temp_root(),
             (long)getpid());
    (void)test_mkdir(dir);
    snprintf(path, sizeof(path), "%s/themes", dir);
    (void)test_mkdir(path);
    snprintf(path, sizeof(path), "%s/themes/custom.json", dir);
    FILE *fp = fopen(path, "wb");
    CHECK(fp != NULL);
    if (fp) {
        fputs("{\"name\":\"custom\",\"tokens\":{"
              "\"--win-radius\":\"14px\",\"--color-accent\":\"#123456\"}}",
              fp);
        fclose(fp);
    }
    test_setenv("DUI_THEME_DIR", dir);
    CHECK(dui_theme_load("custom"));
    CHECK(strcmp(dui_theme_name(), "custom") == 0);
    CHECK(dui_theme_px(T_TOK_WIN_RADIUS) == 14);
    CHECK(dui_theme_color(T_TOK_ACCENT) == 0xFF123456U);
    test_unsetenv("DUI_THEME_DIR");
    dui_theme_load_default();
    CHECK(strcmp(dui_theme_name(), "macos-light") == 0);
    CHECK(dui_theme_px(T_TOK_WIN_RADIUS) == 10);
    (void)remove(path);
    snprintf(path, sizeof(path), "%s/themes", dir);
    (void)test_rmdir(path);
    (void)test_rmdir(dir);

    /* Upstream libdui SDF drawing primitives. */
    static uint32_t buf[40 * 40];
    gfx_t g;
    gfx_init(&g, buf, 40, 40, 40 * 4);
    memset(buf, 0, sizeof(buf));
    dui_draw_rrect_fill(&g, 2, 2, 36, 36, 8, 0xFFFFFFFFU);
    CHECK(buf[20 * 40 + 20] == 0xFFFFFFFFU);
    CHECK(buf[2 * 40 + 2] == 0U);
    dui_draw_clear_clip();
    dui_draw_set_clip(10, 10, 10, 10);
    dui_draw_rrect_fill(&g, 0, 0, 40, 40, 0, 0xFF00FF00U);
    CHECK((buf[12 * 40 + 12] & 0x00FFFFFFU) == 0x0000FF00U);
    CHECK((buf[5 * 40 + 5] & 0x00FFFFFFU) == 0x00FFFFFFU);
    dui_draw_clear_clip();

    /* Portable 8x16 font shim. */
    CHECK(dui_font_init());
    CHECK(dui_font_ready());
    dui_font_t *font = dui_font_role(DUI_FONT_ROLE_UI);
    CHECK(font != NULL);
    CHECK(dui_font_name(font) != NULL);
    CHECK(dui_font_height(font, 16) == 16);
    CHECK(dui_text_width(font, 16, "AB") == 16);
    memset(buf, 0, sizeof(buf));
    dui_text_draw(&g, font, 16, 2, 2, "AB", 0xFFFFFFFFU);
    unsigned long lit = 0;
    for (unsigned long i = 0; i < 40 * 40; i++) {
        if (buf[i] != 0) {
            lit++;
        }
    }
    CHECK(lit > 20);
}

/* ---- port display/demo/screenshot checks -------------------------------- */

typedef struct {
    FILE *fp;
    unsigned long bytes;
    unsigned int header_ok;
} file_sink_t;

static int oa_file_write(const void *data, unsigned long len, void *ctx) {
    file_sink_t *sink = (file_sink_t *)ctx;
    const unsigned char *p = (const unsigned char *)data;
    if (sink->bytes == 0 && len >= 2) {
        sink->header_ok = (p[0] == 'P' && p[1] == '6');
    }
    if (sink->fp) {
        if (fwrite(p, 1, (size_t)len, sink->fp) != (size_t)len) {
            return -1;
        }
    }
    sink->bytes += (unsigned long)len;
    return 0;
}

int main(void) {
    test_protocol();
    test_theme_and_draw();

    static uint32_t fb[OA_DESKTOP_DEMO_WIDTH * OA_DESKTOP_DEMO_HEIGHT];
    oa_desktop_display_t disp;
    CHECK(oa_desktop_mem_display_create(&disp, OA_DESKTOP_DEMO_WIDTH,
                                        OA_DESKTOP_DEMO_HEIGHT, fb,
                                        OA_DESKTOP_DEMO_WIDTH *
                                            OA_DESKTOP_DEMO_HEIGHT) == 0);
    CHECK(disp.hardware == 0 && disp.width == OA_DESKTOP_DEMO_WIDTH);
    CHECK(oa_desktop_render_demo(&disp) == 0);
    CHECK(oa_desktop_refresh(&disp) == 0);
    CHECK(disp.flushes == 1);

    unsigned long pixels =
        (unsigned long)OA_DESKTOP_DEMO_WIDTH * OA_DESKTOP_DEMO_HEIGHT;
    uint32_t accent = dui_theme_color(T_TOK_ACCENT);
    uint32_t content_bg = 0xFF1B202BU;
    unsigned long accent_px = count_color(fb, pixels, accent);
    unsigned long content_px = count_color(fb, pixels, content_bg);
    unsigned long close_px = count_color(fb, pixels, 0xFFFF5F57U);
    unsigned long min_px = count_color(fb, pixels, 0xFFFEBC2EU);
    unsigned long max_px = count_color(fb, pixels, 0xFF28C840U);
    printf("test_edesk: accent=%lu content=%lu traffic=%lu/%lu/%lu\n",
           accent_px, content_px, close_px, min_px, max_px);
    CHECK(accent_px > 80);
    CHECK(content_px > 1000);
    CHECK(close_px > 20 && min_px > 20 && max_px > 20);
    /* Wallpaper pixel away from panels is a dark blue, not zero/black. */
    uint32_t wp = fb[70 * OA_DESKTOP_DEMO_WIDTH + 8];
    CHECK((wp & 0xFF000000U) == 0xFF000000U);
    CHECK(((wp >> 8) & 0xFFU) > ((wp >> 16) & 0xFFU));

    uint32_t checksum = oa_desktop_checksum(fb, sizeof(fb));
    printf("test_edesk: render %ux%u checksum=%08x\n",
           OA_DESKTOP_DEMO_WIDTH, OA_DESKTOP_DEMO_HEIGHT, checksum);
    CHECK(checksum != 0);

    const char *out_path = getenv("OSA_EWOKOS_DESKTOP_SCREENSHOT");
    if (!out_path || !out_path[0]) {
        out_path = "out/ewokos-desktop-preview.ppm";
    }
    (void)test_mkdir("out");
    FILE *fp = fopen(out_path, "wb");
    CHECK(fp != NULL);
    if (fp) {
        file_sink_t sink;
        sink.fp = fp;
        sink.bytes = 0;
        sink.header_ok = 0;
        int rc = oa_desktop_screenshot_ppm(&disp, oa_file_write, &sink);
        fclose(fp);
        CHECK(rc == 0);
        char expect_header[32];
        int hn = snprintf(expect_header, sizeof(expect_header), "P6\n%u %u\n255\n",
                          OA_DESKTOP_DEMO_WIDTH, OA_DESKTOP_DEMO_HEIGHT);
        unsigned long expect_bytes =
            (unsigned long)hn + pixels * 3UL;
        CHECK(sink.header_ok == 1);
        CHECK(sink.bytes == expect_bytes);
        printf("test_edesk: screenshot %s bytes=%lu\n", out_path,
               sink.bytes);
    }
    oa_desktop_mem_display_destroy(&disp);
    CHECK(disp.dev == -1 && disp.gfx.px == NULL);

    printf("test_edesk: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
