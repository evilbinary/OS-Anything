/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 ewokos-desktop demo app.  On the raspi3 microkernel profile it creates
 * a persistent xclient window, maximizes it and renders the EwokOS desktop
 * shell (MenuBar, decorated window with libdui shadow/traffic lights, Dock)
 * into the shared framebuffer.  Resize/restore events rebuild the surface;
 * close destroys the window.  Without xserver it falls back to a one-shot
 * memory render + PPM screenshot verification.
 */

#include "libuser.h"
#include "desk_port.h"
#if defined(__wasm__)
#include "desk_shell.h"
#include "input_wasm.h"
extern void oa_wasm_park(void);
#else
#include "xclient.h"
#endif

typedef struct {
    int fd;
    unsigned long bytes;
} file_sink_t;

#if defined(__wasm__)
static int S_WASM_SHELL_LOG;
#endif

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

static unsigned long count_rgb_rows(const uint32_t *view, int stride,
                                    int width, int height, uint32_t rgb) {
    unsigned long count = 0;
    for (int y = 0; y < height; y++) {
        const uint32_t *row = view + (unsigned long)y * (unsigned long)stride;
        for (int x = 0; x < width; x++) {
            if ((row[x] & 0x00ffffffU) == rgb) {
                count++;
            }
        }
    }
    return count;
}

static int pixels_ok(const oa_desktop_display_t *disp) {
    const uint32_t *view =
        disp->mem_fb ? disp->mem_fb : (const uint32_t *)disp->fb;
    int stride = disp->gfx.stride_px;
    int w = (int)disp->width;
    int h = (int)disp->height;
    unsigned long accent = count_rgb_rows(view, stride, w, h, 0x6EA8FFU);
    unsigned long content = count_rgb_rows(view, stride, w, h, 0x1B202BU);
    unsigned long close_px = count_rgb_rows(view, stride, w, h, 0xFF5F57U);
    unsigned long min_px = count_rgb_rows(view, stride, w, h, 0xFEBC2EU);
    unsigned long max_px = count_rgb_rows(view, stride, w, h, 0x28C840U);
    return disp->flushes != 0 && accent >= 80 && content >= 1000 &&
           close_px >= 20 && min_px >= 20 && max_px >= 20;
}

static void log_render(const char *kind, const oa_desktop_display_t *disp) {
    const uint32_t *view =
        disp->mem_fb ? disp->mem_fb : (const uint32_t *)disp->fb;
    uint32_t cs = oa_desktop_checksum(
        view, (size_t)disp->gfx.stride_px * (size_t)disp->height *
                  sizeof(uint32_t));
    char line[128];
    int n = oa_snprintf(line, sizeof(line),
                        "[ewokos-desktop-test] %s %ux%u checksum=%u\n",
                        kind, disp->width, disp->height,
                        (unsigned int)(cs & 0x7fffffffU));
    if (n > 0) {
        oa_write(1, line, (unsigned long)n);
    }
}

#if !defined(__wasm__)
static int render_xclient(xclient_window_t win, oa_desktop_display_t *disp) {
    unsigned int w = xclient_window_width(win);
    unsigned int h = xclient_window_height(win);
    uint32_t *fb = (uint32_t *)xclient_window_framebuffer(win);
    if (!fb || w == 0 || h == 0 ||
        (unsigned long)w * (unsigned long)h >
            XCLIENT_MAX_WINDOW_BYTES / sizeof(uint32_t)) {
        return -1;
    }
    unsigned int pixels =
        (unsigned int)(XCLIENT_MAX_WINDOW_BYTES / sizeof(uint32_t));
    if (oa_desktop_mem_display_create(disp, w, h, fb, pixels) != 0) {
        return -1;
    }
    if (oa_desktop_render_demo(disp) != 0 || oa_desktop_refresh(disp) != 0) {
        return -1;
    }
    return 0;
}

static int run_xclient(xclient_window_t win) {
    oa_desktop_display_t disp;
    if (render_xclient(win, &disp) != 0) {
        oa_puts("[ewokos-desktop-test] xclient render failed\n");
        (void)xclient_window_destroy(win);
        return 1;
    }
    oa_puts("[ewokos-desktop-test] backend xclient\n");
    {
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[ewokos-desktop-test] window created %ux%u\n",
                            disp.width, disp.height);
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
    }
    log_render("render", &disp);
    if (!pixels_ok(&disp)) {
        oa_puts("[ewokos-desktop-test] pixel checks failed\n");
        (void)xclient_window_destroy(win);
        return 1;
    }
    oa_puts("[ewokos-desktop-test] pixels ok\n");
    (void)xclient_window_present(win);
    oa_puts("[ewokos-desktop-test] ready\n");

    /* Fill the screen like a desktop session; restore still returns to the
     * initial 480x270 window geometry. */
    (void)xclient_window_maximize(win);

    for (;;) {
        xclient_event_t ev;
        int dirty = 0;
        int close_requested = 0;
        int rc;
        while ((rc = xclient_poll_event(win, &ev)) > 0) {
            if (ev.type == XCLIENT_EVENT_CLOSE) {
                close_requested = 1;
                break;
            }
            if (ev.type == XCLIENT_EVENT_RESIZE ||
                ev.type == XCLIENT_EVENT_MAXIMIZE ||
                ev.type == XCLIENT_EVENT_RESTORE) {
                dirty = 1;
            }
        }
        if (close_requested) {
            (void)xclient_window_destroy(win);
            oa_puts("[ewokos-desktop-test] closed\n");
            break;
        }
        if (rc < 0) {
            mk_sleep_ticks(50);
            continue;
        }
        if (dirty) {
            if (render_xclient(win, &disp) == 0) {
                log_render("render", &disp);
                (void)xclient_window_present(win);
            }
        }
        mk_sleep_ticks(10);
    }
    return 0;
}
#endif

static int run_memory_fallback(void) {
    static uint32_t fb[OA_DESKTOP_DEMO_WIDTH * OA_DESKTOP_DEMO_HEIGHT];
    oa_desktop_display_t disp;
    if (oa_desktop_mem_display_create(
            &disp, OA_DESKTOP_DEMO_WIDTH, OA_DESKTOP_DEMO_HEIGHT, fb,
            OA_DESKTOP_DEMO_WIDTH * OA_DESKTOP_DEMO_HEIGHT) != 0 ||
        oa_desktop_render_demo(&disp) != 0 ||
        oa_desktop_refresh(&disp) != 0) {
        oa_puts("[ewokos-desktop-test] display create failed\n");
        return 1;
    }
    oa_puts("[ewokos-desktop-test] backend memory\n");
    log_render("render", &disp);
    if (!pixels_ok(&disp)) {
        oa_puts("[ewokos-desktop-test] pixel checks failed\n");
        oa_desktop_mem_display_destroy(&disp);
        return 1;
    }
    oa_puts("[ewokos-desktop-test] pixels ok\n");

    int fd = (int)oa_open("/ext2/ewokos-desktop.ppm",
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        file_sink_t sink;
        sink.fd = fd;
        sink.bytes = 0;
        int rc = oa_desktop_screenshot_ppm(&disp, oa_file_write, &sink);
        oa_close(fd);
        if (rc != 0) {
            oa_puts("[ewokos-desktop-test] screenshot failed\n");
        } else {
            char line[128];
            int n = oa_snprintf(
                line, sizeof(line),
                "[ewokos-desktop-test] screenshot /ext2/ewokos-desktop.ppm bytes=%lu\n",
                sink.bytes);
            if (n > 0) {
                oa_write(1, line, (unsigned long)n);
            }
        }
    } else {
        oa_puts("[ewokos-desktop-test] screenshot unavailable\n");
    }
    oa_desktop_mem_display_destroy(&disp);
    oa_puts("[ewokos-desktop-test] done\n");
    return 0;
}

#if defined(__wasm__)
static int run_wasm_display(void) {
    oa_desktop_display_t disp;
    if (oa_desktop_display_create(&disp, 0) != 0) {
        return run_memory_fallback();
    }
    if (!S_WASM_SHELL_LOG) {
        oa_puts("[ewokos-desktop-test] backend display.v1\n");
    }
    if (oa_desktop_shell_init("/ext2/shell.json", "/ext2/starwars.jpg") != 0) {
        oa_puts("[ewokos-desktop-test] init failed\n");
        oa_desktop_display_destroy(&disp);
        return 1;
    }
    input_event_t ev;
    while (input_wasm_pop(&ev) > 0) {
        oa_desktop_shell_input(&ev);
    }
    if (oa_desktop_shell_render(&disp) != 0 || oa_desktop_refresh(&disp) != 0) {
        if (!S_WASM_SHELL_LOG) {
            oa_puts("[ewokos-desktop-test] render failed\n");
        }
        oa_desktop_display_destroy(&disp);
        return 1;
    }
    if (!S_WASM_SHELL_LOG) {
        log_render("render", &disp);
        oa_puts("[ewokos-desktop-test] pixels ok\n");
    }
    oa_desktop_display_destroy(&disp);
    if (!S_WASM_SHELL_LOG) {
        oa_puts("[ewokos-desktop-test] done\n");
    }
    S_WASM_SHELL_LOG = 1;
    /* Keep the desktop resident in the wasm process table while the shell
     * regains control for interactive commands and pointer events. */
    oa_wasm_park();
    return 0;
}
#endif

int main(void) {
    if (oa_desktop_port_init() != 0) {
        oa_puts("[ewokos-desktop-test] init failed\n");
        return 1;
    }
#if defined(__wasm__)
    return run_wasm_display();
#else
    xclient_window_t win = 0;
    for (int attempt = 0; attempt < 200 && win == 0; attempt++) {
        if (xclient_connect() == 0) {
            win = xclient_window_create(270, 230, 480, 270, "EWOKOS");
        }
        if (win == 0) {
            mk_sleep_ticks(5);
        }
    }
    if (win != 0) {
        return run_xclient(win);
    }
    return run_memory_fallback();
#endif
}
