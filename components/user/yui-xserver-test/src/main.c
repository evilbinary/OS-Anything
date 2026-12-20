/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 verification app for YUI runtime backend switching:
 *   1. parse JSON and render into a memory framebuffer;
 *   2. switch live to the EL0 xserver via xclient (shared-memory window),
 *      render/present and verify the framebuffer checksum matches memory;
 *   3. switch back to memory, confirming the UI tree/click handlers and
 *      checksum stayed intact across the window destroy/create cycle.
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
    "\"text\":\"YUI XSERVER / RASPI3\",\"style\":{\"color\":\"#7dd3fc\",\"fontSize\":18}},"
    "{\"id\":\"panel\",\"type\":\"View\",\"position\":[16,40],\"size\":[288,118],"
    "\"style\":{\"bgColor\":\"#16233b\",\"borderColor\":\"#263654\","
    "\"borderWidth\":1,\"borderRadius\":12}},"
    "{\"id\":\"subtitle\",\"type\":\"Label\",\"position\":[30,50],\"size\":[260,20],"
    "\"text\":\"RUNTIME BACKEND SWITCH\",\"style\":{\"color\":\"#edf3ff\",\"fontSize\":16}},"
    "{\"id\":\"meta\",\"type\":\"Label\",\"position\":[30,72],\"size\":[260,18],"
    "\"text\":\"MEMORY TO XCLIENT TO MEMORY\","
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
    "{\"id\":\"footer\",\"type\":\"Label\",\"position\":[16,162],\"size\":[280,14],"
    "\"text\":\"RENDERED BY YUI MAIN\","
    "\"style\":{\"color\":\"#5d6b84\",\"fontSize\":14}}"
    "]"
    "}";

typedef struct {
    unsigned long bytes;
    unsigned int hash;
    int header_ok;
} ppm_stats_t;

static int ppm_write(const void *data, unsigned long len, void *ctx) {
    ppm_stats_t *st = (ppm_stats_t *)ctx;
    const unsigned char *p = (const unsigned char *)data;
    if (st->bytes == 0 && len >= 2) {
        st->header_ok = (p[0] == 'P' && p[1] == '6');
    }
    for (unsigned long i = 0; i < len; i++) {
        st->hash ^= p[i];
        st->hash *= 16777619U;
    }
    st->bytes += len;
    return 0;
}

static void log_line(const char *text) {
    oa_puts(text);
}

static void log_value(const char *prefix, long value) {
    char buf[96];
    int n = oa_snprintf(buf, sizeof(buf), "%s%ld\n", prefix, value);
    if (n > 0) {
        oa_write(1, buf, (unsigned long)n);
    }
}

static void log_hex(const char *prefix, unsigned int value) {
    char buf[96];
    int n = oa_snprintf(buf, sizeof(buf), "%s%x\n", prefix, value);
    if (n > 0) {
        oa_write(1, buf, (unsigned long)n);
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

static int clicks = 0;

static void on_click(const char *id, void *user) {
    (void)user;
    if (id && id[0] == 'g' && id[1] == 'o' && id[2] == 0) {
        clicks++;
    }
}

static int screenshot_stats(ppm_stats_t *st) {
    st->bytes = 0;
    st->hash = 2166136261U;
    st->header_ok = 0;
    int rc = oa_yui_screenshot_ppm(ppm_write, st);
    return rc == 0 && st->header_ok ? 0 : -1;
}

int main(void) {
    static uint32_t fb[320 * 180];
    int rc = oa_yui_init_backend(DEMO_JSON, OA_YUI_BACKEND_MEMORY, 320, 180,
                                 fb, sizeof(fb), NULL, "YUI-XWIN");
    if (rc != 0) {
        log_line("[yui-xserver-test] init memory failed\n");
        log_value("[yui-xserver-test] init rc=", rc);
        return 1;
    }
    log_value("[yui-xserver-test] init backend=memory mode=",
              (long)oa_yui_current_backend());
    if (oa_yui_on_click("go", on_click, NULL) != 0) {
        log_line("[yui-xserver-test] click register failed\n");
        oa_yui_shutdown();
        return 1;
    }
    oa_yui_render();
    unsigned long bg = count_rgb(fb, 320 * 180, 0x0b1930U);
    unsigned long btn = count_rgb(fb, 320 * 180, 0x2458e6U);
    unsigned long fill = count_rgb(fb, 320 * 180, 0x65d9a7U);
    unsigned long cyan = count_rgb(fb, 320 * 180, 0x7dd3fcU);
    if (bg < 1000 || btn < 100 || fill < 100 || cyan < 20) {
        log_line("[yui-xserver-test] pixels failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_line("[yui-xserver-test] pixels ok\n");
    int handled = oa_yui_tap(50, 130);
    if (!handled || clicks != 1) {
        log_line("[yui-xserver-test] tap memory failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_line("[yui-xserver-test] tap memory ok\n");
    oa_yui_render();
    uint32_t csum_mem = oa_yui_checksum();
    log_hex("[yui-xserver-test] memory checksum=", csum_mem);
    ppm_stats_t ppm_mem;
    if (screenshot_stats(&ppm_mem) != 0 || ppm_mem.bytes < 1000) {
        log_line("[yui-xserver-test] screenshot memory failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] memory screenshot bytes=",
              (long)ppm_mem.bytes);
    log_hex("[yui-xserver-test] memory screenshot hash=", ppm_mem.hash);

    /* Live switch: memory framebuffer -> EL0 xserver shared-memory window. */
    rc = oa_yui_switch_backend(OA_YUI_BACKEND_XCLIENT);
    if (rc != 0) {
        log_line("[yui-xserver-test] switch xclient failed\n");
        log_value("[yui-xserver-test] switch rc=", rc);
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] switched to xclient mode=",
              (long)oa_yui_current_backend());
    oa_yui_render();
    uint32_t csum_x = oa_yui_checksum();
    log_hex("[yui-xserver-test] xclient checksum=", csum_x);
    if (csum_x != csum_mem) {
        log_line("[yui-xserver-test] xclient checksum mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    int handled_x = oa_yui_tap(50, 130);
    if (!handled_x || clicks != 2) {
        log_line("[yui-xserver-test] tap xclient failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_line("[yui-xserver-test] tap xclient ok tree preserved\n");
    oa_yui_render();
    if (oa_yui_checksum() != csum_mem) {
        log_line("[yui-xserver-test] xclient post-tap checksum mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    oa_yui_input_event_t events[4];
    int ev_count = oa_yui_poll_events(events, 4);
    if (ev_count < 0) {
        log_line("[yui-xserver-test] poll events failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] poll events=", ev_count);
    ppm_stats_t ppm_x;
    if (screenshot_stats(&ppm_x) != 0 || ppm_x.bytes != ppm_mem.bytes ||
        ppm_x.hash != ppm_mem.hash) {
        log_line("[yui-xserver-test] screenshot xclient mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] xclient screenshot bytes=",
              (long)ppm_x.bytes);
    log_hex("[yui-xserver-test] xclient screenshot hash=", ppm_x.hash);

    /* Live switch back: xclient window destroyed, memory framebuffer reused. */
    rc = oa_yui_switch_backend(OA_YUI_BACKEND_MEMORY);
    if (rc != 0) {
        log_line("[yui-xserver-test] switch memory failed\n");
        log_value("[yui-xserver-test] switch rc=", rc);
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] switched back memory mode=",
              (long)oa_yui_current_backend());
    oa_yui_render();
    uint32_t csum_mem2 = oa_yui_checksum();
    log_hex("[yui-xserver-test] memory2 checksum=", csum_mem2);
    if (csum_mem2 != csum_mem) {
        log_line("[yui-xserver-test] memory2 checksum mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    int handled_m2 = oa_yui_tap(50, 130);
    if (!handled_m2 || clicks != 3) {
        log_line("[yui-xserver-test] tap memory2 failed\n");
        oa_yui_shutdown();
        return 1;
    }
    log_line("[yui-xserver-test] tap memory2 ok\n");

    /* Switching to an unavailable backend must fail and leave the current
     * memory backend usable. */
    rc = oa_yui_switch_backend(OA_YUI_BACKEND_DISPLAY);
    if (rc == 0) {
        log_line("[yui-xserver-test] unexpected display switch success\n");
        oa_yui_shutdown();
        return 1;
    }
    if (oa_yui_current_backend() != OA_YUI_BACKEND_MEMORY) {
        log_line("[yui-xserver-test] backend rollback mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    log_value("[yui-xserver-test] display switch rejected rc=", rc);
    oa_yui_render();
    if (oa_yui_checksum() != csum_mem) {
        log_line("[yui-xserver-test] post-rollback checksum mismatch\n");
        oa_yui_shutdown();
        return 1;
    }
    log_line("[yui-xserver-test] backend rollback ok\n");

    oa_yui_shutdown();
    log_line("[yui-xserver-test] done\n");
    return 0;
}
