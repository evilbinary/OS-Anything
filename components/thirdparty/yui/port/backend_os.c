/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * YUI backend for OS-Anything: renders the upstream YUI tree into an XRGB8888
 * framebuffer (memory, display.v1 or xclient) using libuser for tick/display
 * I/O.  Supports TTF text through upstream backend_embed_font (stb_truetype),
 * image loading through stb_image, PNG screenshots, and full pointer/key
 * event dispatch.
 */

#include "yui_backend.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "backend.h"
#include "backend_embed_font.h"
#include "backend_common.h"
#include "component_registry.h"
#include "display.h"
#include "event.h"
#include "layer.h"
#include "layout.h"
#include "libuser.h"
#include "perf/perf.h"
#include "popup_manager.h"
#include "render.h"
#include "screenshot.h"
#include "yui_font3x5.h"

#if defined(__GNUC__)
/* Optional game runtime symbols; weak so minimal builds/tests can omit it. */
extern void game_init(void) __attribute__((weak));
extern void game_update(float dt) __attribute__((weak));
extern void game_render(void) __attribute__((weak));
#endif

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

/* xclient is a runtime component linked through the profile's user_libs.
 * Weak declarations let profiles that keep the original memory/display
 * backends build and run unchanged; the new xserver profiles provide the
 * strong symbols from components/runtime/xclient. */
typedef unsigned int oa_yui_xwin_t;
typedef oa_yui_input_event_t oa_yui_xevent_t;

#if defined(__APPLE__)
/* Mach-O needs weak_import for undefined symbols that may resolve to NULL. */
#define OA_YUI_WEAK __attribute__((weak_import))
#elif defined(__GNUC__)
#define OA_YUI_WEAK __attribute__((weak))
#else
#define OA_YUI_WEAK
#endif
extern int xclient_connect(void) OA_YUI_WEAK;
extern void xclient_disconnect(void) OA_YUI_WEAK;
extern oa_yui_xwin_t xclient_window_create(int x, int y, unsigned int width,
                                           unsigned int height,
                                           const char *title) OA_YUI_WEAK;
extern int xclient_window_destroy(oa_yui_xwin_t win) OA_YUI_WEAK;
extern int xclient_window_set_fullscreen(oa_yui_xwin_t win, int fullscreen)
    OA_YUI_WEAK;
extern void *xclient_window_framebuffer(oa_yui_xwin_t win) OA_YUI_WEAK;
extern int xclient_window_present(oa_yui_xwin_t win) OA_YUI_WEAK;
extern int xclient_poll_event(oa_yui_xwin_t win, oa_yui_xevent_t *event)
    OA_YUI_WEAK;
extern unsigned int xclient_window_buffer_width(oa_yui_xwin_t win)
    OA_YUI_WEAK;
extern unsigned int xclient_window_buffer_height(oa_yui_xwin_t win)
    OA_YUI_WEAK;
extern unsigned int xclient_window_stride(oa_yui_xwin_t win) OA_YUI_WEAK;

#define OA_YUI_MAX_UPDATE_CALLBACKS 16
#define OA_YUI_EINVAL (-22)
#define OA_YUI_ENOSYS (-95)
#define OA_YUI_EIO (-5)

float yui_density = 1.0f;

static uint32_t *g_fb;
static int g_fb_w;
static int g_fb_h;
static int g_stride; /* pixels per row */
static int g_use_display;
static int g_dev = -1;
static unsigned long g_map_size;
static int g_backend_mode; /* 0 none, 1 memory, 2 display.v1, 3 xclient */
static oa_yui_xwin_t g_xwin;
static Rect g_clip;
static int g_clip_enabled;
static YuiRenderMode g_render_mode = YUI_RENDER_MODE_DIRTY;
static UpdateCallback g_update_callbacks[OA_YUI_MAX_UPDATE_CALLBACKS];
static int g_update_callback_count;
static ResizeCallback g_resize_callback;
static int g_auto_frames = -1;
static int g_exit_code;
static int g_running;
static int g_headless;
static int g_home_quit;
Layer *g_ui_root;

/* ---- owned RGBA textures -------------------------------------------------
 * Textures produced by embed_font_render own an EmbedTexture in priv and are
 * released through embed_font_texture_release.  Image/3x5 textures own a raw
 * RGBA pixel buffer and are tracked here so destroy/query/copy can dispatch. */
typedef struct OaOwnedTexture {
    void *priv;
    struct OaOwnedTexture *next;
} OaOwnedTexture;

static OaOwnedTexture *g_owned_textures;

static int owned_texture_contains(const void *priv) {
    for (OaOwnedTexture *it = g_owned_textures; it; it = it->next) {
        if (it->priv == priv) {
            return 1;
        }
    }
    return 0;
}

static void owned_texture_add(void *priv) {
    if (!priv || owned_texture_contains(priv)) {
        return;
    }
    OaOwnedTexture *node = (OaOwnedTexture *)malloc(sizeof(OaOwnedTexture));
    if (!node) {
        return;
    }
    node->priv = priv;
    node->next = g_owned_textures;
    g_owned_textures = node;
}

static void owned_texture_remove(void *priv) {
    OaOwnedTexture **link = &g_owned_textures;
    while (*link) {
        if ((*link)->priv == priv) {
            OaOwnedTexture *victim = *link;
            *link = victim->next;
            free(victim);
            return;
        }
        link = &(*link)->next;
    }
}

static Texture *owned_texture_create(unsigned char *pixels, int w, int h) {
    Texture *tex = (Texture *)calloc(1, sizeof(Texture));
    if (!tex) {
        free(pixels);
        return NULL;
    }
    tex->w = w;
    tex->h = h;
    tex->priv = pixels;
    owned_texture_add(pixels);
    return tex;
}

static const unsigned char *texture_pixels(Texture *texture) {
    if (!texture || !texture->priv) {
        return NULL;
    }
    if (owned_texture_contains(texture->priv)) {
        return (const unsigned char *)texture->priv;
    }
    return embed_font_texture_pixels(texture);
}

/* ---- font cache ---------------------------------------------------------- */
typedef struct OaFontSlot {
    char path[YUI_MAX_PATH];
    int size;
    char weight[24];
    DFont *font;
    int ttf;
} OaFontSlot;

#define OA_YUI_MAX_FONTS 48
static OaFontSlot g_fonts[OA_YUI_MAX_FONTS];
static int g_font_count;

/* ---- clipboard / IME ----------------------------------------------------- */
static char *g_clipboard;
static int g_text_input_active;
static Rect g_text_input_rect;

/* ---- event-state --------------------------------------------------------- */
static int g_last_pointer_x;
static int g_last_pointer_y;

/* PointerEvent consumers only ever look at the embedded YUI fields; the
 * xclient event tail shares the same layout through width/height. */

static int yui_backend_ready(void) {
    return g_fb != NULL && g_fb_w > 0 && g_fb_h > 0 && g_stride > 0;
}

int oa_yui_backend_set_memory(void *pixels, int width, int height,
                              int stride_pixels) {
    if (!pixels || width <= 0 || height <= 0 || stride_pixels < width) {
        return OA_YUI_EINVAL;
    }
    if (g_backend_mode != 0) {
        oa_yui_backend_close();
    }
    g_fb = (uint32_t *)pixels;
    g_fb_w = width;
    g_fb_h = height;
    g_stride = stride_pixels;
    g_use_display = 0;
    g_dev = -1;
    g_backend_mode = 1;
    g_clip_enabled = 0;
    return 0;
}

int oa_yui_backend_open_display(const char *name) {
    int dev = display_open(name);
    if (dev < 0) {
        return dev;
    }
    display_info_t info = {0, 0, 0, 0, 0, 0, 0};
    int rc = display_info(dev, &info);
    if (rc != 0 || info.width == 0 || info.height == 0 || info.pitch == 0 ||
        info.bpp != 32U) {
        display_close(dev);
        return rc < 0 ? rc : OA_YUI_ENOSYS;
    }
    unsigned long map_size = 0;
    void *fb = display_map(dev, &map_size);
    if (!fb) {
        display_close(dev);
        return OA_YUI_ENOSYS;
    }
    g_fb = (uint32_t *)fb;
    g_fb_w = (int)info.width;
    g_fb_h = (int)info.height;
    g_stride = (int)(info.pitch / 4UL);
    if (g_stride < g_fb_w) {
        display_unmap(dev);
        display_close(dev);
        return OA_YUI_ENOSYS;
    }
    g_use_display = 1;
    g_dev = dev;
    g_map_size = map_size;
    g_backend_mode = 2;
    g_clip_enabled = 0;
    return 0;
}

int oa_yui_backend_open_xclient(int width, int height, const char *title) {
    if (width <= 0 || height <= 0) {
        return OA_YUI_EINVAL;
    }
    if (!xclient_connect || !xclient_window_create ||
        !xclient_window_framebuffer || !xclient_window_present ||
        !xclient_window_destroy || !xclient_poll_event) {
        return OA_YUI_ENOSYS;
    }
    if (g_backend_mode != 0) {
        oa_yui_backend_close();
    }
    int rc = xclient_connect();
    if (rc != 0) {
        return rc < 0 ? rc : OA_YUI_ENOSYS;
    }
    oa_yui_xwin_t win = xclient_window_create(40, 40, (unsigned int)width,
                                              (unsigned int)height,
                                              title ? title : "YUI");
    if (win == 0) {
        return OA_YUI_EIO;
    }
    void *fb = xclient_window_framebuffer(win);
    if (!fb) {
        (void)xclient_window_destroy(win);
        return OA_YUI_EIO;
    }
    g_fb = (uint32_t *)fb;
    g_fb_w = width;
    g_fb_h = height;
    g_stride = width;
    g_use_display = 0;
    g_dev = -1;
    g_map_size = 0;
    g_xwin = win;
    g_backend_mode = 3;
    g_clip_enabled = 0;
    return 0;
}

void oa_yui_backend_close(void) {
    if (g_use_display && g_dev >= 0) {
        display_unmap(g_dev);
        display_close(g_dev);
    }
    if (g_backend_mode == 3 && g_xwin != 0) {
        if (xclient_window_destroy) {
            (void)xclient_window_destroy(g_xwin);
        }
        g_xwin = 0;
    }
    g_fb = NULL;
    g_fb_w = 0;
    g_fb_h = 0;
    g_stride = 0;
    g_use_display = 0;
    g_dev = -1;
    g_map_size = 0;
    g_backend_mode = 0;
    g_clip_enabled = 0;
}

int oa_yui_backend_set_fullscreen(int fullscreen) {
    if (g_backend_mode != 3 || g_xwin == 0 || !xclient_window_set_fullscreen) {
        return OA_YUI_ENOSYS;
    }
    return xclient_window_set_fullscreen(g_xwin, fullscreen ? 1 : 0);
}

int oa_yui_backend_mode(void) {
    return g_backend_mode;
}

int oa_yui_backend_poll_event(oa_yui_input_event_t *out) {
    if (!out || g_backend_mode != 3 || g_xwin == 0) {
        return 0;
    }
    if (!xclient_poll_event) {
        return OA_YUI_ENOSYS;
    }
    oa_yui_xevent_t ev;
    memset(&ev, 0, sizeof(ev));
    int rc = xclient_poll_event(g_xwin, &ev);
    if (rc <= 0) {
        return rc;
    }
    *out = ev;
    return 1;
}

static unsigned long g_last_click_ms;
static int g_last_click_x;
static int g_last_click_y;

/* xclient event type values (components/runtime/xclient/include/xclient.h).
 * Kept numeric so the yui runtime library has no hard link dependency on
 * xclient when it is not part of a profile. */
#define OA_XEV_MOUSE_MOVE 1U
#define OA_XEV_MOUSE_DOWN 2U
#define OA_XEV_MOUSE_UP 3U
#define OA_XEV_MOUSE_WHEEL 4U
#define OA_XEV_KEY_DOWN 5U
#define OA_XEV_KEY_UP 6U
#define OA_XEV_FOCUS_IN 7U
#define OA_XEV_FOCUS_OUT 8U
#define OA_XEV_CLOSE 9U
#define OA_XEV_RESIZE 10U
#define OA_XEV_MAXIMIZE 11U
#define OA_XEV_RESTORE 12U
#define OA_XEV_MINIMIZE 13U

int oa_yui_backend_dispatch_event(Layer *root,
                                  const oa_yui_input_event_t *in) {
    if (!root || !in || in->type == 0) {
        return 0;
    }
    oa_yui_input_event_t ev = *in;
    switch (ev.type) {
        case OA_XEV_MOUSE_MOVE: {
            PointerEvent pe;
            memset(&pe, 0, sizeof(pe));
            pe.device = POINTER_DEVICE_MOUSE;
            pe.phase = POINTER_MOVE;
            pe.x = ev.x;
            pe.y = ev.y;
            pe.delta_x = ev.x - g_last_pointer_x;
            pe.delta_y = ev.y - g_last_pointer_y;
            pe.button = 1;
            pe.pointer_id = 0;
            pe.finger_count = 1;
            g_last_pointer_x = ev.x;
            g_last_pointer_y = ev.y;
            return handle_pointer_event(root, &pe);
        }
        case OA_XEV_MOUSE_DOWN:
        case OA_XEV_MOUSE_UP: {
            PointerEvent pe;
            memset(&pe, 0, sizeof(pe));
            pe.device = POINTER_DEVICE_MOUSE;
            pe.phase = ev.type == OA_XEV_MOUSE_DOWN ? POINTER_DOWN
                                                    : POINTER_UP;
            int button = 1;
            if (ev.button & 1U) {
                button = 1;
            } else if (ev.button & 4U) {
                button = 2;
            } else if (ev.button & 2U) {
                button = 3;
            } else if (ev.button >= 1U && ev.button <= 3U) {
                button = (int)ev.button;
            }
            pe.button = button;
            pe.x = ev.x;
            pe.y = ev.y;
            pe.delta_x = ev.x - g_last_pointer_x;
            pe.delta_y = ev.y - g_last_pointer_y;
            pe.finger_count = 1;
            if (ev.type == OA_XEV_MOUSE_DOWN) {
                unsigned long now = (unsigned long)oa_clock_ms();
                int dx = ev.x - g_last_click_x;
                int dy = ev.y - g_last_click_y;
                if (dx < 0) dx = -dx;
                if (dy < 0) dy = -dy;
                if (now - g_last_click_ms <= 400 && dx <= 6 && dy <= 6) {
                    pe.phase = POINTER_DOUBLE_TAP;
                }
                g_last_click_ms = now;
                g_last_click_x = ev.x;
                g_last_click_y = ev.y;
            }
            g_last_pointer_x = ev.x;
            g_last_pointer_y = ev.y;
            return handle_pointer_event(root, &pe);
        }
        case OA_XEV_MOUSE_WHEEL: {
            PointerEvent pe;
            memset(&pe, 0, sizeof(pe));
            pe.device = POINTER_DEVICE_MOUSE;
            pe.phase = POINTER_WHEEL;
            pe.x = ev.x;
            pe.y = ev.y;
            pe.button = 1;
            pe.delta_x = 0;
            pe.delta_y = -ev.wheel;
            pe.finger_count = 1;
            return handle_pointer_event(root, &pe);
        }
        case OA_XEV_KEY_DOWN:
        case OA_XEV_KEY_UP: {
            unsigned int code = ev.keycode;
            unsigned int mapped = code;
            unsigned int ch = 0;
            unsigned int raw_ch = ev.ch ? ev.ch : code;
            if (raw_ch >= 32U && raw_ch < 127U) {
                ch = raw_ch;
            }
            switch (code) {
                case 0x0A:
                case '\r':
                    mapped = SDLK_RETURN;
                    break;
                case '\b':
                    mapped = SDLK_BACKSPACE;
                    break;
                case '\t':
                    mapped = SDLK_TAB;
                    break;
                case 0x1B:
                    mapped = SDLK_ESCAPE;
                    break;
                case 0x7F:
                    mapped = SDLK_DELETE;
                    break;
                case 0x48:
                    mapped = SDLK_UP;
                    break;
                case 0x50:
                    mapped = SDLK_DOWN;
                    break;
                case 0x4B:
                    mapped = SDLK_LEFT;
                    break;
                case 0x4D:
                    mapped = SDLK_RIGHT;
                    break;
                case 0x47:
                    mapped = SDLK_HOME;
                    break;
                case 0x4F:
                    mapped = SDLK_END;
                    break;
                case 0x53:
                    mapped = SDLK_DELETE;
                    break;
                default:
                    break;
            }
            KeyEvent ke;
            memset(&ke, 0, sizeof(ke));
            ke.type = ev.type == OA_XEV_KEY_DOWN ? KEY_EVENT_DOWN
                                                 : KEY_EVENT_UP;
            ke.data.key.key_code = (int)mapped;
            ke.data.key.mod = (int)ev.mods;
            ke.data.key.repeat = 0;
            handle_key_event(root, &ke);
            if (ev.type == OA_XEV_KEY_DOWN && ch != 0) {
                /* Only emit printable text (control/arrow keys have ch==0
                 * unless raw_ch was printable). */
                if (!(code == 0x48 || code == 0x50 || code == 0x4B ||
                      code == 0x4D || code == 0x47 || code == 0x4F ||
                      code == 0x53)) {
                    KeyEvent te;
                    memset(&te, 0, sizeof(te));
                    te.type = KEY_EVENT_TEXT_INPUT;
                    te.data.text.text[0] = (char)ch;
                    te.data.text.text[1] = '\0';
                    handle_key_event(root, &te);
                }
            }
            return 1;
        }
        case OA_XEV_FOCUS_IN:
        case OA_XEV_FOCUS_OUT: {
            WindowEvent we;
            memset(&we, 0, sizeof(we));
            we.type = ev.type == OA_XEV_FOCUS_IN ? WINDOW_FOCUS_GAINED
                                                 : WINDOW_FOCUS_LOST;
            we.width = g_fb_w;
            we.height = g_fb_h;
            handle_window_event(root, &we);
            return 1;
        }
        case OA_XEV_RESIZE:
        case OA_XEV_MAXIMIZE:
        case OA_XEV_RESTORE: {
            if (g_backend_mode == 3 && g_xwin != 0 && ev.width > 0 &&
                ev.height > 0) {
                unsigned int bw = ev.width;
                unsigned int bh = ev.height;
                unsigned int stride_bytes = ev.width * 4U;
                if (xclient_window_buffer_width) {
                    unsigned int v = xclient_window_buffer_width(g_xwin);
                    if (v > 0) bw = v;
                }
                if (xclient_window_buffer_height) {
                    unsigned int v = xclient_window_buffer_height(g_xwin);
                    if (v > 0) bh = v;
                }
                if (xclient_window_stride) {
                    unsigned int v = xclient_window_stride(g_xwin);
                    if (v >= bw * 4U) stride_bytes = v;
                }
                g_fb_w = (int)bw;
                g_fb_h = (int)bh;
                g_stride = (int)(stride_bytes / 4U);
                layout_resize(root, (int)ev.width, (int)ev.height);
            }
            WindowEvent we;
            memset(&we, 0, sizeof(we));
            we.type = WINDOW_RESIZED;
            we.width = (int)ev.width;
            we.height = (int)ev.height;
            handle_window_event(root, &we);
            return 1;
        }
        case OA_XEV_MINIMIZE: {
            WindowEvent we;
            memset(&we, 0, sizeof(we));
            we.type = WINDOW_MINIMIZED;
            handle_window_event(root, &we);
            return 1;
        }
        case OA_XEV_CLOSE:
            backend_request_quit(0);
            return 1;
        default:
            break;
    }
    return 0;
}

int oa_yui_backend_poll_and_dispatch(Layer *root) {
    int count = 0;
    if (!root || g_backend_mode != 3 || g_xwin == 0 || !xclient_poll_event) {
        return 0;
    }
    for (;;) {
        oa_yui_input_event_t ev;
        memset(&ev, 0, sizeof(ev));
        int rc = xclient_poll_event(g_xwin, &ev);
        if (rc <= 0) {
            break;
        }
        oa_yui_backend_dispatch_event(root, &ev);
        count++;
        if (count >= 64) {
            break;
        }
    }
    return count;
}

uint32_t oa_yui_backend_pixel(int x, int y) {
    if (!yui_backend_ready() || x < 0 || y < 0 || x >= g_fb_w ||
        y >= g_fb_h) {
        return 0;
    }
    return g_fb[(unsigned long)y * g_stride + x] & 0x00ffffffU;
}

unsigned long oa_yui_backend_count_color(uint32_t rgb) {
    if (!yui_backend_ready()) {
        return 0;
    }
    unsigned long count = 0;
    for (int y = 0; y < g_fb_h; y++) {
        const uint32_t *row = g_fb + (unsigned long)y * g_stride;
        for (int x = 0; x < g_fb_w; x++) {
            if ((row[x] & 0x00ffffffU) == rgb) {
                count++;
            }
        }
    }
    return count;
}

uint32_t oa_yui_backend_checksum(void) {
    if (!yui_backend_ready()) {
        return 0;
    }
    uint32_t hash = 2166136261U;
    for (int y = 0; y < g_fb_h; y++) {
        const unsigned char *row =
            (const unsigned char *)(g_fb + (unsigned long)y * g_stride);
        for (int x = 0; x < g_fb_w * 4; x++) {
            hash ^= row[x];
            hash *= 16777619U;
        }
    }
    return hash;
}

static int write_all(oa_yui_write_fn fn, void *ctx, const void *data,
                     unsigned long len) {
    return fn(data, len, ctx) == 0 ? 0 : OA_YUI_EIO;
}

int oa_yui_backend_screenshot_ppm(oa_yui_write_fn write, void *ctx) {
    if (!yui_backend_ready() || !write) {
        return OA_YUI_EINVAL;
    }
    char header[64];
    int n = snprintf(header, sizeof(header), "P6\n%d %d\n255\n", g_fb_w,
                     g_fb_h);
    if (n <= 0 || n >= (int)sizeof(header)) {
        return OA_YUI_EINVAL;
    }
    int rc = write_all(write, ctx, header, (unsigned long)n);
    if (rc != 0) {
        return rc;
    }
    unsigned char row[3 * 512];
    for (int y = 0; y < g_fb_h; y++) {
        const uint32_t *src = g_fb + (unsigned long)y * g_stride;
        for (int x0 = 0; x0 < g_fb_w; x0 += 512) {
            int count = g_fb_w - x0;
            if (count > 512) {
                count = 512;
            }
            for (int i = 0; i < count; i++) {
                uint32_t px = src[x0 + i];
                row[i * 3 + 0] = (unsigned char)((px >> 16) & 0xffU);
                row[i * 3 + 1] = (unsigned char)((px >> 8) & 0xffU);
                row[i * 3 + 2] = (unsigned char)(px & 0xffU);
            }
            rc = write_all(write, ctx, row, (unsigned long)(count * 3));
            if (rc != 0) {
                return rc;
            }
        }
    }
    return 0;
}

static int compute_clip(const Rect *rect, int *x0, int *y0, int *x1, int *y1) {
    if (!yui_backend_ready() || !rect) {
        return 0;
    }
    *x0 = rect->x;
    *y0 = rect->y;
    *x1 = rect->x + rect->w;
    *y1 = rect->y + rect->h;
    if (*x0 < 0) {
        *x0 = 0;
    }
    if (*y0 < 0) {
        *y0 = 0;
    }
    if (*x1 > g_fb_w) {
        *x1 = g_fb_w;
    }
    if (*y1 > g_fb_h) {
        *y1 = g_fb_h;
    }
    if (g_clip_enabled) {
        if (*x0 < g_clip.x) {
            *x0 = g_clip.x;
        }
        if (*y0 < g_clip.y) {
            *y0 = g_clip.y;
        }
        if (*x1 > g_clip.x + g_clip.w) {
            *x1 = g_clip.x + g_clip.w;
        }
        if (*y1 > g_clip.y + g_clip.h) {
            *y1 = g_clip.y + g_clip.h;
        }
    }
    return *x0 < *x1 && *y0 < *y1;
}

static void blend_pixel(uint32_t *dst, Color color) {
    if (color.a == 0) {
        return;
    }
    if (color.a == 255) {
        *dst = 0xff000000U | ((uint32_t)color.r << 16) |
               ((uint32_t)color.g << 8) | (uint32_t)color.b;
        return;
    }
    uint32_t old = *dst;
    uint32_t dr = (old >> 16) & 0xffU;
    uint32_t dg = (old >> 8) & 0xffU;
    uint32_t db = old & 0xffU;
    uint32_t a = color.a;
    uint32_t inv = 255U - a;
    uint32_t r = ((uint32_t)color.r * a + dr * inv) / 255U;
    uint32_t g = ((uint32_t)color.g * a + dg * inv) / 255U;
    uint32_t b = ((uint32_t)color.b * a + db * inv) / 255U;
    *dst = 0xff000000U | (r << 16) | (g << 8) | b;
}

static void fill_span(int x0, int x1, int y, Color color) {
    if (!yui_backend_ready() || y < 0 || y >= g_fb_h || x0 >= x1) {
        return;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    if (x1 > g_fb_w) {
        x1 = g_fb_w;
    }
    if (g_clip_enabled) {
        int cx0 = g_clip.x;
        int cx1 = g_clip.x + g_clip.w;
        int cy0 = g_clip.y;
        int cy1 = g_clip.y + g_clip.h;
        if (y < cy0 || y >= cy1) {
            return;
        }
        if (x0 < cx0) {
            x0 = cx0;
        }
        if (x1 > cx1) {
            x1 = cx1;
        }
        if (x0 >= x1) {
            return;
        }
    }
    uint32_t *row = g_fb + (unsigned long)y * g_stride;
    for (int x = x0; x < x1; x++) {
        blend_pixel(&row[x], color);
    }
}

static void fb_fill_rect(const Rect *rect, Color color) {
    int x0;
    int y0;
    int x1;
    int y1;
    if (!compute_clip(rect, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int y = y0; y < y1; y++) {
        fill_span(x0, x1, y, color);
    }
}

static float aa_absf(float v) {
    return v < 0.0f ? -v : v;
}

/* Signed distance to a rounded rectangle (negative inside).  Pixel centres
 * are at integer + 0.5, matching the AA convention used by libdui. */
static float rrect_sdf(float px, float py, float x, float y, float w, float h,
                       float r) {
    float hw = w * 0.5f;
    float hh = h * 0.5f;
    float cx = x + hw;
    float cy = y + hh;
    float rr = r;
    if (rr < 0.0f) {
        rr = 0.0f;
    }
    if (rr > hw) {
        rr = hw;
    }
    if (rr > hh) {
        rr = hh;
    }
    float qx = aa_absf(px - cx) - (hw - rr);
    float qy = aa_absf(py - cy) - (hh - rr);
    float ox = qx > 0.0f ? qx : 0.0f;
    float oy = qy > 0.0f ? qy : 0.0f;
    float outside = sqrtf(ox * ox + oy * oy);
    float inside = qx > qy ? qx : qy;
    if (inside > 0.0f) {
        inside = 0.0f;
    }
    return outside + inside - rr;
}

static int aa_coverage(float d) {
    float c = 0.5f - d;
    if (c <= 0.0f) {
        return 0;
    }
    if (c >= 1.0f) {
        return 255;
    }
    return (int)(c * 255.0f + 0.5f);
}

static void blend_pixel_cov(uint32_t *dst, Color color, int cov) {
    if (cov <= 0 || color.a == 0) {
        return;
    }
    if (cov < 255) {
        color.a = (unsigned char)(((unsigned int)color.a *
                                   (unsigned int)cov + 127U) / 255U);
    }
    blend_pixel(dst, color);
}

static void rounded_rect_color(const Rect *rect, Color color, int radius) {
    if (!rect || rect->w <= 0 || rect->h <= 0 || color.a == 0) {
        return;
    }
    if (radius <= 0) {
        fb_fill_rect(rect, color);
        return;
    }
    int x0;
    int y0;
    int x1;
    int y1;
    if (!compute_clip(rect, &x0, &y0, &x1, &y1)) {
        return;
    }
    float r = (float)radius;
    if (r > (float)rect->w * 0.5f) {
        r = (float)rect->w * 0.5f;
    }
    if (r > (float)rect->h * 0.5f) {
        r = (float)rect->h * 0.5f;
    }
    if (r <= 0.0f) {
        for (int y = y0; y < y1; y++) {
            fill_span(x0, x1, y, color);
        }
        return;
    }
    int inner_left = rect->x + (int)r;
    int inner_right = rect->x + rect->w - (int)r;
    float fx = (float)rect->x;
    float fy = (float)rect->y;
    float fw = (float)rect->w;
    float fh = (float)rect->h;
    for (int y = y0; y < y1; y++) {
        int local = y - rect->y;
        int corner_row = local < (int)r || local >= rect->h - (int)r;
        if (!corner_row) {
            fill_span(x0, x1, y, color);
            continue;
        }
        int mid_start = x0 > inner_left ? x0 : inner_left;
        int mid_end = x1 < inner_right ? x1 : inner_right;
        if (mid_start < mid_end) {
            fill_span(mid_start, mid_end, y, color);
        }
        int left_start = x0;
        int left_end = x1 < inner_left ? x1 : inner_left;
        for (int x = left_start; x < left_end; x++) {
            float d = rrect_sdf((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw,
                                fh, r);
            int cov = aa_coverage(d);
            if (cov > 0) {
                blend_pixel_cov(&g_fb[(unsigned long)y * g_stride + x], color,
                                cov);
            }
        }
        int right_start = x0 > inner_right ? x0 : inner_right;
        for (int x = right_start; x < x1; x++) {
            if (x >= left_start && x < left_end) {
                continue;
            }
            float d = rrect_sdf((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw,
                                fh, r);
            int cov = aa_coverage(d);
            if (cov > 0) {
                blend_pixel_cov(&g_fb[(unsigned long)y * g_stride + x], color,
                                cov);
            }
        }
    }
}

/* ---- backend.h implementation ------------------------------------------- */

int backend_init(void) {
    yui_component_registry_init();
    yui_components_register_builtin();
    g_update_callback_count = 0;
    g_resize_callback = NULL;
    g_auto_frames = -1;
    g_exit_code = 0;
    g_running = 0;
    g_headless = 0;
    g_home_quit = 0;
    g_text_input_active = 0;
    if (game_init) {
        game_init();
    }
    return 0;
}

void backend_quit(void) {
    oa_yui_backend_close();
}

void backend_set_render_mode(YuiRenderMode mode) {
    g_render_mode = mode;
}

YuiRenderMode backend_get_render_mode(void) {
    return g_render_mode;
}

float backend_get_density(void) {
    return yui_density > 0.0f ? yui_density : 1.0f;
}

void backend_set_density(float density) {
    if (density > 0.0f) {
        yui_density = density;
    }
}

int backend_set_volume(int volume) {
    (void)volume;
    return -1;
}

int backend_get_volume(void) {
    return -1;
}

int backend_set_brightness(int brightness) {
    (void)brightness;
    return -1;
}

int backend_get_brightness(void) {
    return -1;
}

int backend_spawn(const char *cmd) {
    (void)cmd;
    return -1;
}

void backend_set_auto_frames(int frames) {
    g_auto_frames = frames;
}

void backend_request_quit(int exit_code) {
    g_exit_code = exit_code;
    g_running = 0;
}

void backend_set_home_quit(int enable) {
    g_home_quit = enable;
}

int backend_get_exit_code(void) {
    return g_exit_code;
}

int backend_should_quit(void) {
    return !g_running;
}

void backend_set_headless(int on) {
    g_headless = on;
}

int backend_is_headless(void) {
    return g_headless;
}

void backend_set_ui_root(Layer *root) {
    g_ui_root = root;
}

void backend_register_update_callback(UpdateCallback callback) {
    if (callback && g_update_callback_count < OA_YUI_MAX_UPDATE_CALLBACKS) {
        g_update_callbacks[g_update_callback_count++] = callback;
    }
}

void backend_set_resize_callback(ResizeCallback callback) {
    g_resize_callback = callback;
}

void backend_get_windowsize(int *width, int *height) {
    if (width) {
        *width = g_fb_w;
    }
    if (height) {
        *height = g_fb_h;
    }
}

void backend_set_windowsize(int width, int height) {
    (void)width;
    (void)height;
}

void backend_set_window_title(char *title) {
    (void)title;
}

void backend_set_resizable(int resizable) {
    (void)resizable;
}

void backend_set_minimum_windowsize(int width, int height) {
    (void)width;
    (void)height;
}

void backend_delay(int delay) {
    (void)delay;
}

Uint32 backend_get_ticks(void) {
    long ms = oa_clock_ms();
    return ms > 0 ? (Uint32)ms : 0U;
}

void backend_get_pointer_state(int *x, int *y) {
    if (x) {
        *x = g_last_pointer_x;
    }
    if (y) {
        *y = g_last_pointer_y;
    }
}

void backend_render_present(void) {
    if (g_use_display && g_dev >= 0) {
        (void)display_flush(g_dev);
    } else if (g_backend_mode == 3 && g_xwin != 0) {
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#endif
        if (xclient_window_present) {
            (void)xclient_window_present(g_xwin);
        }
    }
}

void backend_render_clear_color(unsigned char r, unsigned char g,
                                unsigned char b, unsigned char a) {
    Rect full = {0, 0, g_fb_w, g_fb_h};
    Color color = {r, g, b, a};
    int saved = g_clip_enabled;
    g_clip_enabled = 0;
    fb_fill_rect(&full, color);
    g_clip_enabled = saved;
}

void backend_render_fill_rect(Rect *rect, Color color) {
    fb_fill_rect(rect, color);
}

void backend_render_fill_rect_color(Rect *rect, unsigned char r,
                                    unsigned char g, unsigned char b,
                                    unsigned char a) {
    Color color = {r, g, b, a};
    fb_fill_rect(rect, color);
}

void backend_render_rect(Rect *rect, Color color) {
    if (!rect || rect->w <= 0 || rect->h <= 0) {
        return;
    }
    Rect top = {rect->x, rect->y, rect->w, 1};
    Rect bottom = {rect->x, rect->y + rect->h - 1, rect->w, 1};
    Rect left = {rect->x, rect->y, 1, rect->h};
    Rect right = {rect->x + rect->w - 1, rect->y, 1, rect->h};
    fb_fill_rect(&top, color);
    fb_fill_rect(&bottom, color);
    fb_fill_rect(&left, color);
    fb_fill_rect(&right, color);
}

void backend_render_rect_color(Rect *rect, unsigned char r, unsigned char g,
                               unsigned char b, unsigned char a) {
    Color color = {r, g, b, a};
    backend_render_rect(rect, color);
}

void backend_render_rounded_rect(Rect *rect, Color color, int radius) {
    rounded_rect_color(rect, color, radius);
}

void backend_render_rounded_rect_color(Rect *rect, unsigned char r,
                                       unsigned char g, unsigned char b,
                                       unsigned char a, int radius) {
    Color color = {r, g, b, a};
    rounded_rect_color(rect, color, radius);
}

void backend_render_rounded_rect_with_border(Rect *rect, Color bg_color,
                                             int radius, int border_width,
                                             Color border_color) {
    if (!rect || rect->w <= 0 || rect->h <= 0 || border_width <= 0) {
        return;
    }
    rounded_rect_color(rect, border_color, radius);
    Rect inner = *rect;
    inner.x += border_width;
    inner.y += border_width;
    inner.w -= border_width * 2;
    inner.h -= border_width * 2;
    if (inner.w > 0 && inner.h > 0) {
        int r2 = radius - border_width;
        rounded_rect_color(&inner, bg_color, r2 > 0 ? r2 : 0);
    }
}

/* ---- blurred drop shadow ------------------------------------------------ */

/* Fills the shadow body coverage into an 8-bit alpha map. */
static void shadow_fill_alpha(uint8_t *alpha, int aw, int x0, int y0, int w,
                              int h, int radius, unsigned char a) {
    if (!alpha || w <= 0 || h <= 0 || a == 0) {
        return;
    }
    int r = radius;
    if (r < 0) {
        r = 0;
    }
    if (r > w / 2) {
        r = w / 2;
    }
    if (r > h / 2) {
        r = h / 2;
    }
    float fx = (float)x0;
    float fy = (float)y0;
    float fw = (float)w;
    float fh = (float)h;
    float fr = (float)r;
    for (int py = 0; py < h; py++) {
        int y = y0 + py;
        uint8_t *row = alpha + (size_t)y * (size_t)aw;
        int corner = r > 0 && (py < r || py >= h - r);
        if (!corner) {
            memset(row + x0, a, (size_t)w);
            continue;
        }
        int mid_l = x0 + r;
        int mid_r = x0 + w - r;
        if (mid_l < mid_r) {
            memset(row + mid_l, a, (size_t)(mid_r - mid_l));
        }
        for (int x = x0; x < mid_l; x++) {
            int cov = aa_coverage(rrect_sdf((float)x + 0.5f,
                                            (float)y + 0.5f, fx, fy, fw, fh,
                                            fr));
            row[x] = (uint8_t)(((unsigned int)a * (unsigned int)cov + 127U) /
                               255U);
        }
        for (int x = mid_r; x < x0 + w; x++) {
            int cov = aa_coverage(rrect_sdf((float)x + 0.5f,
                                            (float)y + 0.5f, fx, fy, fw, fh,
                                            fr));
            row[x] = (uint8_t)(((unsigned int)a * (unsigned int)cov + 127U) /
                               255U);
        }
    }
}

/* Separable sliding-window box blur on an 8-bit coverage map.  A couple of
 * passes approximate a Gaussian falloff (same approach as upstream YUI's
 * SDL/desktop shadow cache) without per-pixel kernel lookups. */
static void shadow_blur_alpha(uint8_t *alpha, int w, int h, int radius) {
    if (radius <= 0 || w <= 0 || h <= 0) {
        return;
    }
    if (radius > 24) {
        radius = 24;
    }
    uint8_t *tmp = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!tmp) {
        return;
    }
    int win = radius * 2 + 1;
    for (int y = 0; y < h; y++) {
        const uint8_t *s = alpha + (size_t)y * (size_t)w;
        uint8_t *d = tmp + (size_t)y * (size_t)w;
        int sum = 0;
        for (int k = -radius; k <= radius; k++) {
            int sx = k < 0 ? 0 : (k >= w ? w - 1 : k);
            sum += (int)s[sx];
        }
        for (int x = 0; x < w; x++) {
            d[x] = (uint8_t)(sum / win);
            int out = x - radius;
            int in = x + radius + 1;
            if (out < 0) {
                out = 0;
            }
            if (in >= w) {
                in = w - 1;
            }
            sum += (int)s[in] - (int)s[out];
        }
    }
    for (int x = 0; x < w; x++) {
        int sum = 0;
        for (int k = -radius; k <= radius; k++) {
            int sy = k < 0 ? 0 : (k >= h ? h - 1 : k);
            sum += (int)tmp[(size_t)sy * (size_t)w + (size_t)x];
        }
        for (int y = 0; y < h; y++) {
            alpha[(size_t)y * (size_t)w + (size_t)x] =
                (uint8_t)(sum / win);
            int out = y - radius;
            int in = y + radius + 1;
            if (out < 0) {
                out = 0;
            }
            if (in >= h) {
                in = h - 1;
            }
            sum += (int)tmp[(size_t)in * (size_t)w + (size_t)x] -
                   (int)tmp[(size_t)out * (size_t)w + (size_t)x];
        }
    }
    free(tmp);
}

void backend_render_shadow(const Rect *rect, int radius, int offset_x,
                           int offset_y, int blur, int spread, Color color) {
    if (!rect || color.a == 0 || rect->w <= 0 || rect->h <= 0 ||
        !yui_backend_ready()) {
        return;
    }
    Rect base;
    base.x = rect->x + offset_x - spread;
    base.y = rect->y + offset_y - spread;
    base.w = rect->w + spread * 2;
    base.h = rect->h + spread * 2;
    if (base.w <= 0 || base.h <= 0) {
        return;
    }
    int body_r = radius + (spread > 0 ? spread : 0);
    if (blur <= 0) {
        rounded_rect_color(&base, color, body_r);
        return;
    }
    int pad = blur;
    if (pad > 32) {
        pad = 32;
    }
    int out_w = base.w + pad * 2;
    int out_h = base.h + pad * 2;
    uint8_t *alpha = (uint8_t *)calloc((size_t)out_w * (size_t)out_h, 1);
    if (!alpha) {
        return;
    }
    shadow_fill_alpha(alpha, out_w, pad, pad, base.w, base.h, body_r,
                      color.a);
    int br = blur > 20 ? 20 : blur;
    int passes = blur >= 16 ? 3 : 2;
    for (int p = 0; p < passes; p++) {
        int rad = br / passes;
        if (p == passes - 1) {
            rad = br - rad * (passes - 1);
        }
        if (rad < 1) {
            rad = 1;
        }
        shadow_blur_alpha(alpha, out_w, out_h, rad);
    }
    int cx0 = 0;
    int cy0 = 0;
    int cx1 = g_fb_w;
    int cy1 = g_fb_h;
    if (g_clip_enabled) {
        if (cx0 < g_clip.x) {
            cx0 = g_clip.x;
        }
        if (cy0 < g_clip.y) {
            cy0 = g_clip.y;
        }
        if (cx1 > g_clip.x + g_clip.w) {
            cx1 = g_clip.x + g_clip.w;
        }
        if (cy1 > g_clip.y + g_clip.h) {
            cy1 = g_clip.y + g_clip.h;
        }
    }
    int ox = base.x - pad;
    int oy = base.y - pad;
    for (int y = 0; y < out_h; y++) {
        int fy = oy + y;
        if (fy < cy0 || fy >= cy1) {
            continue;
        }
        uint32_t *row = g_fb + (unsigned long)fy * g_stride;
        const uint8_t *arow = alpha + (size_t)y * (size_t)out_w;
        for (int x = 0; x < out_w; x++) {
            int fx = ox + x;
            if (fx < cx0 || fx >= cx1) {
                continue;
            }
            uint8_t al = arow[x];
            if (al == 0) {
                continue;
            }
            Color c = color;
            c.a = al;
            blend_pixel(&row[fx], c);
        }
    }
    free(alpha);
}

static Color gradient_sample(const Color *colors, int count, float t) {
    if (t <= 0.0f || count <= 1) {
        return colors[0];
    }
    if (t >= 1.0f) {
        return colors[count - 1];
    }
    float pos = t * (float)(count - 1);
    int idx = (int)pos;
    float frac = pos - (float)idx;
    if (idx >= count - 1) {
        idx = count - 2;
        frac = 1.0f;
    }
    Color a = colors[idx];
    Color b = colors[idx + 1];
    Color c;
    c.r = (unsigned char)(a.r + (int)((float)(b.r - a.r) * frac));
    c.g = (unsigned char)(a.g + (int)((float)(b.g - a.g) * frac));
    c.b = (unsigned char)(a.b + (int)((float)(b.b - a.b) * frac));
    c.a = (unsigned char)(a.a + (int)((float)(b.a - a.a) * frac));
    return c;
}

void backend_render_rounded_gradient(const Rect *rect, int radius, int vertical,
                                     const Color *colors, int count) {
    if (!rect || !colors || count <= 0 || rect->w <= 0 || rect->h <= 0) {
        return;
    }
    if (count == 1) {
        rounded_rect_color(rect, colors[0], radius);
        return;
    }
    int cx0;
    int cy0;
    int cx1;
    int cy1;
    if (!compute_clip(rect, &cx0, &cy0, &cx1, &cy1)) {
        return;
    }
    float r = (float)radius;
    if (r < 0.0f) {
        r = 0.0f;
    }
    if (r > (float)rect->w * 0.5f) {
        r = (float)rect->w * 0.5f;
    }
    if (r > (float)rect->h * 0.5f) {
        r = (float)rect->h * 0.5f;
    }
    float fx = (float)rect->x;
    float fy = (float)rect->y;
    float fw = (float)rect->w;
    float fh = (float)rect->h;
    int inner_left = rect->x + (int)r;
    int inner_right = rect->x + rect->w - (int)r;
    for (int row = 0; row < rect->h; row++) {
        int y = rect->y + row;
        if (y < cy0 || y >= cy1) {
            continue;
        }
        float tv = rect->h > 1 ? (float)row / (float)(rect->h - 1) : 0.0f;
        int corner_row = row < (int)r || row >= rect->h - (int)r;
        if (vertical) {
            Color c = gradient_sample(colors, count, tv);
            if (!corner_row) {
                int xa = cx0;
                int xb = cx1;
                if (xa < xb) {
                    fill_span(xa, xb, y, c);
                }
                continue;
            }
        }
        int mid_start = cx0 > inner_left ? cx0 : inner_left;
        int mid_end = cx1 < inner_right ? cx1 : inner_right;
        if (!corner_row && mid_start < mid_end && vertical) {
            fill_span(mid_start, mid_end, y,
                      gradient_sample(colors, count, tv));
            continue;
        }
        for (int x = cx0; x < cx1; x++) {
            int cov = 255;
            if (corner_row) {
                cov = aa_coverage(rrect_sdf((float)x + 0.5f, (float)y + 0.5f,
                                            fx, fy, fw, fh, r));
            }
            if (cov <= 0) {
                continue;
            }
            float th = rect->w > 1 ? (float)(x - rect->x) /
                                         (float)(rect->w - 1)
                                   : 0.0f;
            Color c = gradient_sample(colors, count, vertical ? tv : th);
            blend_pixel_cov(&g_fb[(unsigned long)y * g_stride + x], c, cov);
        }
    }
}

/* Anti-aliased segment with round caps, coordinates in continuous pixels
 * where pixel (x,y) has its centre at (x+0.5, y+0.5). */
static void fm_line_aa(float x0, float y0, float x1, float y1,
                       float half_width, Color color) {
    if (!yui_backend_ready() || color.a == 0) {
        return;
    }
    if (half_width < 0.0f) {
        half_width = 0.0f;
    }
    float reach = half_width + 0.5f;
    float min_x = (x0 < x1 ? x0 : x1) - reach;
    float max_x = (x0 > x1 ? x0 : x1) + reach;
    float min_y = (y0 < y1 ? y0 : y1) - reach;
    float max_y = (y0 > y1 ? y0 : y1) + reach;
    int ix0 = (int)floorf(min_x);
    int iy0 = (int)floorf(min_y);
    int ix1 = (int)ceilf(max_x) + 1;
    int iy1 = (int)ceilf(max_y) + 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > g_fb_w) ix1 = g_fb_w;
    if (iy1 > g_fb_h) iy1 = g_fb_h;
    if (g_clip_enabled) {
        if (ix0 < g_clip.x) ix0 = g_clip.x;
        if (iy0 < g_clip.y) iy0 = g_clip.y;
        if (ix1 > g_clip.x + g_clip.w) ix1 = g_clip.x + g_clip.w;
        if (iy1 > g_clip.y + g_clip.h) iy1 = g_clip.y + g_clip.h;
    }
    if (ix0 >= ix1 || iy0 >= iy1) {
        return;
    }
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    for (int py = iy0; py < iy1; py++) {
        float cy = (float)py + 0.5f;
        uint32_t *row = g_fb + (unsigned long)py * g_stride;
        for (int px = ix0; px < ix1; px++) {
            float cx = (float)px + 0.5f;
            float qx = cx - x0;
            float qy = cy - y0;
            float t = 0.0f;
            if (len2 > 1e-6f) {
                t = (qx * dx + qy * dy) / len2;
                if (t < 0.0f) t = 0.0f;
                else if (t > 1.0f) t = 1.0f;
            }
            float ddx = qx - t * dx;
            float ddy = qy - t * dy;
            float dist = sqrtf(ddx * ddx + ddy * ddy);
            float cov = half_width + 0.5f - dist;
            if (cov <= 0.0f) {
                continue;
            }
            int icov = cov >= 1.0f ? 255 : (int)(cov * 255.0f + 0.5f);
            blend_pixel_cov(&row[px], color, icov);
        }
    }
}

void backend_render_line(int x1, int y1, int x2, int y2, Color color) {
    if (!yui_backend_ready()) {
        return;
    }
    fm_line_aa((float)x1 + 0.5f, (float)y1 + 0.5f,
               (float)x2 + 0.5f, (float)y2 + 0.5f, 0.5f, color);
}

void backend_render_arc(int center_x, int center_y, int radius,
                        float start_angle, float end_angle, Color color,
                        int line_width) {
    if (!yui_backend_ready() || radius <= 0 || line_width <= 0) {
        return;
    }
    float sweep = end_angle - start_angle;
    while (sweep <= 0.0f) {
        sweep += 360.0f;
    }
    if (sweep > 360.0f) {
        sweep = 360.0f;
    }
    /* Upstream angles are degrees, 0 at 12 o'clock, clockwise. */
    float start_rad = (start_angle - 90.0f) * (float)M_PI / 180.0f;
    float sweep_rad = sweep * (float)M_PI / 180.0f;
    float cx = (float)center_x + 0.5f;
    float cy = (float)center_y + 0.5f;
    float half = (float)line_width * 0.5f;
    int segments = (int)((float)radius * sweep_rad / 2.5f);
    if (segments < 12) segments = 12;
    if (segments > 180) segments = 180;
    float start_x = cx + (float)radius * cosf(start_rad);
    float start_y = cy + (float)radius * sinf(start_rad);
    float prev_x = start_x;
    float prev_y = start_y;
    for (int i = 1; i <= segments; i++) {
        float a = start_rad + sweep_rad * (float)i / (float)segments;
        float x = cx + (float)radius * cosf(a);
        float y = cy + (float)radius * sinf(a);
        fm_line_aa(prev_x, prev_y, x, y, half, color);
        prev_x = x;
        prev_y = y;
    }
    if (sweep >= 359.5f) {
        fm_line_aa(prev_x, prev_y, start_x, start_y, half, color);
    }
}

static unsigned char clamp_u8(int v) {
    if (v < 0) {
        return 0;
    }
    if (v > 255) {
        return 255;
    }
    return (unsigned char)v;
}

static float backdrop_rounded_coverage(const Rect *rect, int corner_radius,
                                       int px, int py) {
    if (!rect || corner_radius <= 0 || rect->w <= 0 || rect->h <= 0) {
        return 1.0f;
    }
    int r = corner_radius;
    int maxr = rect->w < rect->h ? rect->w : rect->h;
    if (r > maxr / 2) {
        r = maxr / 2;
    }
    if (r <= 0) {
        return 1.0f;
    }
    float fx = (float)px + 0.5f - (float)rect->x;
    float fy = (float)py + 0.5f - (float)rect->y;
    float w = (float)rect->w;
    float h = (float)rect->h;
    if (fx < 0.0f || fy < 0.0f || fx > w || fy > h) {
        return 0.0f;
    }
    if (fx >= (float)r && fx <= w - (float)r) {
        return 1.0f;
    }
    if (fy >= (float)r && fy <= h - (float)r) {
        return 1.0f;
    }
    float cx = fx < (float)r ? (float)r : w - (float)r;
    float cy = fy < (float)r ? (float)r : h - (float)r;
    float dx = fx - cx;
    float dy = fy - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    float cov = (float)r - dist + 0.5f;
    if (cov <= 0.0f) {
        return 0.0f;
    }
    if (cov >= 1.0f) {
        return 1.0f;
    }
    return cov;
}

void backend_render_backdrop_filter_rounded(Rect *rect, int corner_radius,
                                            int blur_radius,
                                            float saturation,
                                            float brightness) {
    if (!yui_backend_ready() || !rect || rect->w <= 0 || rect->h <= 0) {
        return;
    }
    int x0;
    int y0;
    int x1;
    int y1;
    if (!compute_clip(rect, &x0, &y0, &x1, &y1)) {
        return;
    }
    int w = x1 - x0;
    int h = y1 - y0;
    if (blur_radius > 20) {
        blur_radius = 20;
    }
    if (saturation <= 0.0f) {
        saturation = 0.0f;
    }
    if (brightness <= 0.0f) {
        brightness = 0.0f;
    }
    if (blur_radius <= 0) {
        if (saturation == 1.0f && brightness == 1.0f) {
            return;
        }
        for (int y = y0; y < y1; y++) {
            uint32_t *row = g_fb + (unsigned long)y * g_stride;
            for (int x = x0; x < x1; x++) {
                float cov = backdrop_rounded_coverage(rect, corner_radius,
                                                      x, y);
                if (cov <= 0.0f) {
                    continue;
                }
                uint32_t px = row[x];
                int old_r = (int)((px >> 16) & 0xffU);
                int old_g = (int)((px >> 8) & 0xffU);
                int old_b = (int)(px & 0xffU);
                int r = old_r;
                int g = old_g;
                int b = old_b;
                int gray = (r * 77 + g * 150 + b * 29) >> 8;
                r = (int)((float)gray + ((float)(r - gray) * saturation));
                g = (int)((float)gray + ((float)(g - gray) * saturation));
                b = (int)((float)gray + ((float)(b - gray) * saturation));
                r = (int)((float)r * brightness);
                g = (int)((float)g * brightness);
                b = (int)((float)b * brightness);
                if (cov < 1.0f) {
                    r = (int)((float)r * cov + (float)old_r * (1.0f - cov) + 0.5f);
                    g = (int)((float)g * cov + (float)old_g * (1.0f - cov) + 0.5f);
                    b = (int)((float)b * cov + (float)old_b * (1.0f - cov) + 0.5f);
                }
                row[x] = 0xff000000U | ((uint32_t)clamp_u8(r) << 16) |
                         ((uint32_t)clamp_u8(g) << 8) |
                         (uint32_t)clamp_u8(b);
            }
        }
        return;
    }
    uint32_t *src = (uint32_t *)malloc((size_t)w * (size_t)h * 4U);
    uint32_t *tmp = (uint32_t *)malloc((size_t)w * (size_t)h * 4U);
    if (!src || !tmp) {
        free(src);
        free(tmp);
        return;
    }
    for (int y = 0; y < h; y++) {
        memcpy(src + (size_t)y * (size_t)w,
               g_fb + (unsigned long)(y0 + y) * g_stride + x0,
               (size_t)w * 4U);
    }
    int br = blur_radius;
    for (int y = 0; y < h; y++) {
        const uint32_t *srow = src + (size_t)y * (size_t)w;
        uint32_t *drow = tmp + (size_t)y * (size_t)w;
        long sum_r = 0;
        long sum_g = 0;
        long sum_b = 0;
        int win = br * 2 + 1;
        for (int k = -br; k <= br; k++) {
            int sx = k < 0 ? 0 : (k >= w ? w - 1 : k);
            uint32_t p = srow[sx];
            sum_r += (long)((p >> 16) & 0xffU);
            sum_g += (long)((p >> 8) & 0xffU);
            sum_b += (long)(p & 0xffU);
        }
        for (int x = 0; x < w; x++) {
            drow[x] = 0xff000000U |
                      ((uint32_t)(sum_r / win) << 16) |
                      ((uint32_t)(sum_g / win) << 8) |
                      (uint32_t)(sum_b / win);
            int out_x = x - br;
            int in_x = x + br + 1;
            if (out_x < 0) out_x = 0;
            if (out_x >= w) out_x = w - 1;
            if (in_x < 0) in_x = 0;
            if (in_x >= w) in_x = w - 1;
            uint32_t po = srow[out_x];
            uint32_t pi = srow[in_x];
            sum_r += (long)((pi >> 16) & 0xffU) - (long)((po >> 16) & 0xffU);
            sum_g += (long)((pi >> 8) & 0xffU) - (long)((po >> 8) & 0xffU);
            sum_b += (long)(pi & 0xffU) - (long)(po & 0xffU);
        }
    }
    for (int x = 0; x < w; x++) {
        long sum_r = 0;
        long sum_g = 0;
        long sum_b = 0;
        int win = br * 2 + 1;
        for (int k = -br; k <= br; k++) {
            int sy = k < 0 ? 0 : (k >= h ? h - 1 : k);
            uint32_t p = tmp[(size_t)sy * (size_t)w + (size_t)x];
            sum_r += (long)((p >> 16) & 0xffU);
            sum_g += (long)((p >> 8) & 0xffU);
            sum_b += (long)(p & 0xffU);
        }
        for (int y = 0; y < h; y++) {
            int r = (int)(sum_r / win);
            int g = (int)(sum_g / win);
            int b = (int)(sum_b / win);
            int gray = (r * 77 + g * 150 + b * 29) >> 8;
            r = (int)((float)gray + ((float)(r - gray) * saturation));
            g = (int)((float)gray + ((float)(g - gray) * saturation));
            b = (int)((float)gray + ((float)(b - gray) * saturation));
            r = (int)((float)r * brightness);
            g = (int)((float)g * brightness);
            b = (int)((float)b * brightness);
            int gx = x0 + x;
            int gy = y0 + y;
            float cov = backdrop_rounded_coverage(rect, corner_radius, gx, gy);
            if (cov > 0.0f) {
                if (cov < 1.0f) {
                    uint32_t old = g_fb[(unsigned long)gy * g_stride + gx];
                    int old_r = (int)((old >> 16) & 0xffU);
                    int old_g = (int)((old >> 8) & 0xffU);
                    int old_b = (int)(old & 0xffU);
                    r = (int)((float)r * cov + (float)old_r * (1.0f - cov) + 0.5f);
                    g = (int)((float)g * cov + (float)old_g * (1.0f - cov) + 0.5f);
                    b = (int)((float)b * cov + (float)old_b * (1.0f - cov) + 0.5f);
                }
                g_fb[(unsigned long)gy * g_stride + gx] =
                    0xff000000U | ((uint32_t)clamp_u8(r) << 16) |
                    ((uint32_t)clamp_u8(g) << 8) | (uint32_t)clamp_u8(b);
            }
            int out_y = y - br;
            int in_y = y + br + 1;
            if (out_y < 0) out_y = 0;
            if (out_y >= h) out_y = h - 1;
            if (in_y < 0) in_y = 0;
            if (in_y >= h) in_y = h - 1;
            uint32_t po = tmp[(size_t)out_y * (size_t)w + (size_t)x];
            uint32_t pi = tmp[(size_t)in_y * (size_t)w + (size_t)x];
            sum_r += (long)((pi >> 16) & 0xffU) - (long)((po >> 16) & 0xffU);
            sum_g += (long)((pi >> 8) & 0xffU) - (long)((po >> 8) & 0xffU);
            sum_b += (long)(pi & 0xffU) - (long)(po & 0xffU);
        }
    }
    free(src);
    free(tmp);
}

void backend_render_backdrop_filter(Rect *rect, int blur_radius,
                                    float saturation, float brightness) {
    backend_render_backdrop_filter_rounded(rect, 0, blur_radius,
                                           saturation, brightness);
}

void backend_render_bezier_cubic(int x0, int y0, int cx1, int cy1, int cx2,
                                 int cy2, int x1, int y1, Color color,
                                 int width) {
    if (!yui_backend_ready()) {
        return;
    }
    if (width < 1) {
        width = 1;
    }
    float half = (float)width * 0.5f;
    float f0x = (float)x0 + 0.5f;
    float f0y = (float)y0 + 0.5f;
    float f1x = (float)cx1 + 0.5f;
    float f1y = (float)cy1 + 0.5f;
    float f2x = (float)cx2 + 0.5f;
    float f2y = (float)cy2 + 0.5f;
    float f3x = (float)x1 + 0.5f;
    float f3y = (float)y1 + 0.5f;
    float d01 = sqrtf((f1x - f0x) * (f1x - f0x) + (f1y - f0y) * (f1y - f0y));
    float d12 = sqrtf((f2x - f1x) * (f2x - f1x) + (f2y - f1y) * (f2y - f1y));
    float d23 = sqrtf((f3x - f2x) * (f3x - f2x) + (f3y - f2y) * (f3y - f2y));
    int segments = (int)((d01 + d12 + d23) / 5.0f);
    if (segments < 16) segments = 16;
    if (segments > 96) segments = 96;
    float prev_x = f0x;
    float prev_y = f0y;
    for (int i = 1; i <= segments; i++) {
        float t = (float)i / (float)segments;
        float u = 1.0f - t;
        float x = u * u * u * f0x + 3.0f * u * u * t * f1x +
                  3.0f * u * t * t * f2x + t * t * t * f3x;
        float y = u * u * u * f0y + 3.0f * u * u * t * f1y +
                  3.0f * u * t * t * f2y + t * t * t * f3y;
        fm_line_aa(prev_x, prev_y, x, y, half, color);
        prev_x = x;
        prev_y = y;
    }
}

void backend_render_get_clip_rect(Rect *prev_clip) {
    if (!prev_clip) {
        return;
    }
    if (g_clip_enabled) {
        *prev_clip = g_clip;
        return;
    }
    prev_clip->x = 0;
    prev_clip->y = 0;
    prev_clip->w = g_fb_w;
    prev_clip->h = g_fb_h;
}

void backend_render_set_clip_rect(Rect *clip) {
    if (!clip || clip->w <= 0 || clip->h <= 0) {
        g_clip_enabled = 0;
        return;
    }
    g_clip = *clip;
    g_clip_enabled = 1;
}

static int base64_value(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static unsigned char *base64_decode(const char *in, size_t len,
                                    size_t *out_len) {
    if (!in || !out_len) {
        return NULL;
    }
    unsigned char *out = (unsigned char *)malloc((len / 4 + 1) * 3 + 4);
    if (!out) {
        return NULL;
    }
    size_t o = 0;
    int val = 0;
    int bits = -8;
    for (size_t i = 0; i < len; i++) {
        int c = (unsigned char)in[i];
        if (c == '=') {
            break;
        }
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            continue;
        }
        int d = base64_value(c);
        if (d < 0) {
            continue;
        }
        val = (val << 6) | d;
        bits += 6;
        if (bits >= 0) {
            out[o++] = (unsigned char)((val >> bits) & 0xff);
            bits -= 8;
        }
    }
    *out_len = o;
    return out;
}

Texture *backend_load_texture(char *path) {
    if (!path || !path[0]) {
        return NULL;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char *pixels = stbi_load(path, &w, &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return NULL;
    }
    return owned_texture_create(pixels, w, h);
}

Texture *backend_load_texture_from_base64(const char *base64_data,
                                          size_t data_len) {
    if (!base64_data || data_len == 0) {
        return NULL;
    }
    size_t decoded_len = 0;
    unsigned char *decoded = base64_decode(base64_data, data_len, &decoded_len);
    if (!decoded || decoded_len == 0) {
        free(decoded);
        return NULL;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char *pixels = stbi_load_from_memory(decoded, (int)decoded_len,
                                                  &w, &h, &comp, 4);
    free(decoded);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return NULL;
    }
    return owned_texture_create(pixels, w, h);
}

static DFont *font_cache_find(const char *path, int size,
                              const char *weight) {
    for (int i = 0; i < g_font_count; i++) {
        OaFontSlot *slot = &g_fonts[i];
        if (slot->size == size &&
            strcmp(slot->path, path) == 0 &&
            strcmp(slot->weight, weight) == 0) {
            return slot->font;
        }
    }
    return NULL;
}

static int oa_weight_contains(const char *weight, const char *needle) {
    if (!weight || !needle || !needle[0]) {
        return 0;
    }
    size_t n = strlen(needle);
    for (; *weight; weight++) {
        size_t i = 0;
        while (i < n) {
            char a = weight[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            i++;
        }
        if (i == n) return 1;
    }
    return 0;
}

/* Prefer a real sibling weight file when available (e.g. Roboto-Bold.ttf
 * next to Roboto-Regular.ttf) instead of coarse 1px synthetic emboldening. */
static DFont *oa_load_variant_font(const char *path, int size,
                                   const char *weight) {
    int wants_bold = oa_weight_contains(weight, "bold") ||
                     oa_weight_contains(weight, "heavy") ||
                     oa_weight_contains(weight, "black") ||
                     oa_weight_contains(weight, "medium");
    if (!wants_bold) {
        return NULL;
    }
    const char *suffix = "-Regular.ttf";
    size_t plen = strlen(path);
    size_t slen = strlen(suffix);
    if (plen <= slen || strcmp(path + plen - slen, suffix) != 0) {
        return NULL;
    }
    const char *variant_suffix = "-Bold.ttf";
    size_t vlen = strlen(variant_suffix);
    if (plen - slen + vlen + 1 > YUI_MAX_PATH) {
        return NULL;
    }
    char variant[YUI_MAX_PATH];
    memcpy(variant, path, plen - slen);
    memcpy(variant + plen - slen, variant_suffix, vlen + 1);
    return embed_font_load_with_weight(variant, size, "normal");
}

DFont *backend_load_font_with_weight(char *font_path, int size,
                                     const char *weight) {
    const char *path = (font_path && font_path[0]) ? font_path : "builtin.ttf";
    const char *wgt = (weight && weight[0]) ? weight : "normal";
    if (size <= 0) {
        size = 16;
    }
    DFont *cached = font_cache_find(path, size, wgt);
    if (cached) {
        return cached;
    }
    DFont *font = oa_load_variant_font(path, size, wgt);
    int ttf = font != NULL;
    if (!font) {
        font = embed_font_load_with_weight(path, size, wgt);
        ttf = font != NULL;
    }
    if (!font) {
        /* No TTF available: fall back to the built-in 3x5 bitmap font so
         * headless tests and minimal images still render text. */
        font = (DFont *)calloc(1, sizeof(DFont));
        if (!font) {
            return NULL;
        }
        font->size = size;
        font->priv = NULL;
    }
    if (g_font_count < OA_YUI_MAX_FONTS) {
        OaFontSlot *slot = &g_fonts[g_font_count++];
        memset(slot, 0, sizeof(*slot));
        snprintf(slot->path, sizeof(slot->path), "%s", path);
        snprintf(slot->weight, sizeof(slot->weight), "%s", wgt);
        slot->size = size;
        slot->font = font;
        slot->ttf = ttf;
    }
    return font;
}

DFont *backend_load_font(char *font_path, int size) {
    return backend_load_font_with_weight(font_path, size, "normal");
}

static int font_scale(const DFont *font) {
    int size = font && font->size > 0 ? font->size : 16;
    int scale = (size + 2) / 6;
    if (scale < 1) {
        scale = 1;
    }
    if (scale > 6) {
        scale = 6;
    }
    return scale;
}

int backend_measure_text_width(DFont *font, const char *text) {
    if (!text || !text[0]) {
        return 0;
    }
    if (font && font->priv) {
        return embed_font_measure_text(font, text);
    }
    int scale = font_scale(font);
    int len = 0;
    while (text[len]) {
        len++;
    }
    int width = len * 4 * scale - scale;
    int density = (int)backend_get_density();
    if (density < 1) {
        density = 1;
    }
    return width / density;
}

Texture *backend_render_texture(DFont *font, const char *text, Color color) {
    if (!text || !text[0] || color.a == 0) {
        return NULL;
    }
    if (font && font->priv) {
        return embed_font_render(font, text, color);
    }
    int scale = font_scale(font);
    int len = 0;
    while (text[len]) {
        len++;
    }
    int w = len * 4 * scale - scale;
    int h = 5 * scale;
    if (w < 1) {
        w = 1;
    }
    unsigned long bytes = (unsigned long)w * (unsigned long)h * 4UL;
    unsigned char *pixels = (unsigned char *)malloc(bytes);
    if (!pixels) {
        return NULL;
    }
    memset(pixels, 0, bytes);
    int cursor_x = 0;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch == '\n' || ch == '\r' || ch == '\t') {
            ch = ' ';
        }
        const uint8_t *glyph = yui_font3x5_glyph((int)ch);
        for (int row = 0; row < 5; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 3; col++) {
                if (!(bits & (4U >> col))) {
                    continue;
                }
                for (int sy = 0; sy < scale; sy++) {
                    int py = row * scale + sy;
                    for (int sx = 0; sx < scale; sx++) {
                        int px = cursor_x + col * scale + sx;
                        if (px >= w || py >= h) {
                            continue;
                        }
                        unsigned long off =
                            ((unsigned long)py * (unsigned long)w +
                             (unsigned long)px) *
                            4UL;
                        pixels[off + 0] = color.r;
                        pixels[off + 1] = color.g;
                        pixels[off + 2] = color.b;
                        pixels[off + 3] = color.a;
                    }
                }
            }
        }
        cursor_x += 4 * scale;
    }
    return owned_texture_create(pixels, w, h);
}

void backend_render_text_destroy(Texture *texture) {
    if (!texture) {
        return;
    }
    if (texture->priv && owned_texture_contains(texture->priv)) {
        owned_texture_remove(texture->priv);
        free(texture->priv);
        free(texture);
        return;
    }
    embed_font_texture_release(texture);
}

int backend_query_texture(Texture *texture, Uint32 *format, int *access,
                          int *w, int *h) {
    if (!texture) {
        if (w) {
            *w = 0;
        }
        if (h) {
            *h = 0;
        }
        return -1;
    }
    if (format) {
        *format = 0;
    }
    if (access) {
        *access = 0;
    }
    if (w) {
        *w = texture->w;
    }
    if (h) {
        *h = texture->h;
    }
    return 0;
}

static void fm_texel(const unsigned char *src, int sw, int sh, int x, int y,
                     int min_x, int max_x, int min_y, int max_y, float out[4]) {
    if (x < min_x) x = min_x;
    else if (x > max_x) x = max_x;
    if (y < min_y) y = min_y;
    else if (y > max_y) y = max_y;
    if (x < 0) x = 0;
    else if (x >= sw) x = sw - 1;
    if (y < 0) y = 0;
    else if (y >= sh) y = sh - 1;
    const unsigned char *p = src + (((unsigned long)y * (unsigned long)sw +
                                     (unsigned long)x) * 4UL);
    out[0] = (float)p[0];
    out[1] = (float)p[1];
    out[2] = (float)p[2];
    out[3] = (float)p[3];
}

static void fm_blit_texture(Texture *texture, const Rect *srcrect,
                            const Rect *dstrect, const Color *tint,
                            int radius) {
    if (!texture || !dstrect || !yui_backend_ready()) {
        return;
    }
    const unsigned char *src = texture_pixels(texture);
    if (!src) {
        return;
    }
    int sw = texture->w;
    int sh = texture->h;
    int sx0 = srcrect ? srcrect->x : 0;
    int sy0 = srcrect ? srcrect->y : 0;
    int src_w = srcrect && srcrect->w > 0 ? srcrect->w : sw;
    int src_h = srcrect && srcrect->h > 0 ? srcrect->h : sh;
    if (sx0 < 0) {
        src_w += sx0;
        sx0 = 0;
    }
    if (sy0 < 0) {
        src_h += sy0;
        sy0 = 0;
    }
    if (sx0 >= sw || sy0 >= sh) {
        return;
    }
    if (sx0 + src_w > sw) src_w = sw - sx0;
    if (sy0 + src_h > sh) src_h = sh - sy0;
    if (src_w <= 0 || src_h <= 0) {
        return;
    }
    int dst_w = dstrect->w > 0 ? dstrect->w : src_w;
    int dst_h = dstrect->h > 0 ? dstrect->h : src_h;
    if (radius > dst_w / 2) {
        radius = dst_w / 2;
    }
    if (radius > dst_h / 2) {
        radius = dst_h / 2;
    }
    int exact = (dst_w == src_w && dst_h == src_h);
    int min_x = sx0;
    int max_x = sx0 + src_w - 1;
    int min_y = sy0;
    int max_y = sy0 + src_h - 1;
    for (int y = 0; y < dst_h; y++) {
        int dy = dstrect->y + y;
        if (dy < 0 || dy >= g_fb_h) {
            continue;
        }
        if (g_clip_enabled &&
            (dy < g_clip.y || dy >= g_clip.y + g_clip.h)) {
            continue;
        }
        float v = ((float)y + 0.5f) * (float)src_h / (float)dst_h;
        for (int x = 0; x < dst_w; x++) {
            int dx = dstrect->x + x;
            if (dx < 0 || dx >= g_fb_w) {
                continue;
            }
            if (g_clip_enabled &&
                (dx < g_clip.x || dx >= g_clip.x + g_clip.w)) {
                continue;
            }
            Color c;
            if (exact) {
                float p[4];
                fm_texel(src, sw, sh, sx0 + x, sy0 + y,
                         min_x, max_x, min_y, max_y, p);
                c.r = (unsigned char)p[0];
                c.g = (unsigned char)p[1];
                c.b = (unsigned char)p[2];
                c.a = (unsigned char)p[3];
            } else {
                float u = ((float)x + 0.5f) * (float)src_w / (float)dst_w;
                float fx = (float)sx0 + u - 0.5f;
                float fy = (float)sy0 + v - 0.5f;
                int x0 = (int)floorf(fx);
                int y0 = (int)floorf(fy);
                float tx = fx - (float)x0;
                float ty = fy - (float)y0;
                float p00[4], p10[4], p01[4], p11[4];
                fm_texel(src, sw, sh, x0, y0, min_x, max_x, min_y, max_y, p00);
                fm_texel(src, sw, sh, x0 + 1, y0, min_x, max_x, min_y, max_y, p10);
                fm_texel(src, sw, sh, x0, y0 + 1, min_x, max_x, min_y, max_y, p01);
                fm_texel(src, sw, sh, x0 + 1, y0 + 1, min_x, max_x, min_y, max_y, p11);
                float w00 = (1.0f - tx) * (1.0f - ty);
                float w10 = tx * (1.0f - ty);
                float w01 = (1.0f - tx) * ty;
                float w11 = tx * ty;
                float a00 = p00[3] / 255.0f;
                float a10 = p10[3] / 255.0f;
                float a01 = p01[3] / 255.0f;
                float a11 = p11[3] / 255.0f;
                float aw = w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11;
                if (aw <= 1e-6f) {
                    continue;
                }
                float r = (w00 * a00 * p00[0] + w10 * a10 * p10[0] +
                           w01 * a01 * p01[0] + w11 * a11 * p11[0]) / aw;
                float g = (w00 * a00 * p00[1] + w10 * a10 * p10[1] +
                           w01 * a01 * p01[1] + w11 * a11 * p11[1]) / aw;
                float b = (w00 * a00 * p00[2] + w10 * a10 * p10[2] +
                           w01 * a01 * p01[2] + w11 * a11 * p11[2]) / aw;
                c.r = clamp_u8((int)(r + 0.5f));
                c.g = clamp_u8((int)(g + 0.5f));
                c.b = clamp_u8((int)(b + 0.5f));
                c.a = clamp_u8((int)(aw * 255.0f + 0.5f));
            }
            if (tint) {
                c.r = (unsigned char)((c.r * tint->r + 127) / 255);
                c.g = (unsigned char)((c.g * tint->g + 127) / 255);
                c.b = (unsigned char)((c.b * tint->b + 127) / 255);
                c.a = (unsigned char)((c.a * tint->a + 127) / 255);
            }
            if (radius > 0) {
                float d = rrect_sdf((float)dx + 0.5f, (float)dy + 0.5f,
                                    (float)dstrect->x, (float)dstrect->y,
                                    (float)dst_w, (float)dst_h,
                                    (float)radius);
                int cov = aa_coverage(d);
                if (cov <= 0) {
                    continue;
                }
                if (cov < 255) {
                    c.a = (unsigned char)((c.a * cov + 127) / 255);
                }
            }
            if (c.a == 0) {
                continue;
            }
            blend_pixel(&g_fb[(unsigned long)dy * g_stride + dx], c);
        }
    }
}

void backend_render_text_copy(Texture *texture, const Rect *srcrect,
                              const Rect *dstrect) {
    fm_blit_texture(texture, srcrect, dstrect, NULL, 0);
}

void backend_render_texture_tinted(Texture *texture, const Rect *srcrect,
                                   const Rect *dstrect, Color tint) {
    fm_blit_texture(texture, srcrect, dstrect, &tint, 0);
}

void backend_render_texture_rounded(Texture *texture, const Rect *srcrect,
                                    const Rect *dstrect, int radius) {
    fm_blit_texture(texture, srcrect, dstrect, NULL, radius);
}

char *backend_get_clipboard_text(void) {
    return strdup(g_clipboard ? g_clipboard : "");
}

void backend_set_clipboard_text(const char *text) {
    free(g_clipboard);
    g_clipboard = NULL;
    if (text) {
        g_clipboard = strdup(text);
    }
}

void backend_start_text_input(void) {
    g_text_input_active = 1;
}

void backend_stop_text_input(void) {
    g_text_input_active = 0;
}

void backend_set_text_input_rect(Rect *rect) {
    if (rect) {
        g_text_input_rect = *rect;
    }
}

void backend_set_titlebar_color(Color bg, Color text) {
    (void)bg;
    (void)text;
}

void backend_set_window_icon(const char *path) {
    (void)path;
}

void backend_set_font_fallback_path(const char *path) {
    if (!path) {
        return;
    }
    /* Kept for upstream parity; embedded font path renders the primary TTF
     * and the legacy 3x5 fallback covers missing primary files. */
    (void)path;
}

int backend_has_font_fallback(void) {
    return 0;
}

void backend_texture_cache_invalidate(void) {
    embed_font_texture_cache_invalidate();
}

void backend_texture_cache_pin(DFont *font, const char *text, Color color) {
    if (!font || !font->priv || !text) {
        return;
    }
    Texture *tex = embed_font_render(font, text, color);
    if (tex) {
        embed_font_texture_release(tex);
    }
}

void backend_texture_cache_warmup(DFont *font, const char **texts, int count,
                                  Color color) {
    if (!font || !font->priv || !texts) {
        return;
    }
    for (int i = 0; i < count; i++) {
        if (texts[i]) {
            Texture *tex = embed_font_render(font, texts[i], color);
            if (tex) {
                embed_font_texture_release(tex);
            }
        }
    }
}

/* Fast PNG writer for EL0 screenshots.
 *
 * stb_image_write's compressor tries 5 PNG filters per row and a hash-chain
 * zlib encoder at quality 8; on emulated AArch64 that costs ~3-18s per
 * 1280x720 screenshot and made verification dominate runtime.  This writer
 * uses PNG Up filtering, fixed-Huffman deflate and a 4-entry hash cache,
 * producing 250-700KB PNGs of the same screenshots in a fraction of the time.
 */

static uint32_t g_oa_png_crc_table[256];
static int g_oa_png_crc_ready;

static void oa_png_crc_setup(void) {
    if (g_oa_png_crc_ready) {
        return;
    }
    for (unsigned int n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) {
            c = (c & 1U) ? (0xedb88320U ^ (c >> 1)) : (c >> 1);
        }
        g_oa_png_crc_table[n] = c;
    }
    g_oa_png_crc_ready = 1;
}

static uint32_t oa_png_crc_update(uint32_t crc, const unsigned char *data,
                                  size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc = g_oa_png_crc_table[(crc ^ data[i]) & 0xffU] ^ (crc >> 8);
    }
    return crc;
}

static void oa_png_put_be32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)(value >> 24);
    p[1] = (unsigned char)(value >> 16);
    p[2] = (unsigned char)(value >> 8);
    p[3] = (unsigned char)value;
}

static uint32_t oa_png_adler32(const unsigned char *data, size_t len) {
    uint32_t a = 1U;
    uint32_t b = 0U;
    size_t offset = 0;
    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > 5552U) {
            chunk = 5552U;
        }
        for (size_t i = 0; i < chunk; i++) {
            a += data[offset + i];
            b += a;
        }
        a %= 65521U;
        b %= 65521U;
        offset += chunk;
    }
    return (b << 16) | a;
}

#define OA_PNG_HASH_BITS 14
#define OA_PNG_HASH_SIZE (1U << OA_PNG_HASH_BITS)
#define OA_PNG_HASH_CHAIN 4
static int32_t g_oa_png_head[OA_PNG_HASH_SIZE][OA_PNG_HASH_CHAIN];

static inline uint32_t oa_png_hash3(const unsigned char *d) {
    return ((uint32_t)d[0] * 2654435761u ^
            (uint32_t)d[1] * 2246822519u ^
            (uint32_t)d[2] * 3266489917u) >> (32 - OA_PNG_HASH_BITS);
}

static inline void oa_png_hash_insert(size_t pos, const unsigned char *data,
                                      size_t len) {
    if (pos + 3 > len) {
        return;
    }
    uint32_t h = oa_png_hash3(data + pos);
    for (int k = OA_PNG_HASH_CHAIN - 1; k > 0; k--) {
        g_oa_png_head[h][k] = g_oa_png_head[h][k - 1];
    }
    g_oa_png_head[h][0] = (int32_t)pos;
}

typedef struct {
    unsigned char *buf;
    size_t cap;
    size_t len;
    uint32_t bitbuf;
    int bitcnt;
    int overflow;
} OaPngBitWriter;

static void oa_png_bw_init(OaPngBitWriter *w, unsigned char *buf, size_t cap) {
    w->buf = buf;
    w->cap = cap;
    w->len = 0;
    w->bitbuf = 0;
    w->bitcnt = 0;
    w->overflow = 0;
}

static void oa_png_bw_byte(OaPngBitWriter *w, unsigned char b) {
    if (w->len < w->cap) {
        w->buf[w->len] = b;
    } else {
        w->overflow = 1;
    }
    w->len++;
}

static void oa_png_bw_bits(OaPngBitWriter *w, uint32_t v, int n) {
    w->bitbuf |= v << w->bitcnt;
    w->bitcnt += n;
    while (w->bitcnt >= 8) {
        oa_png_bw_byte(w, (unsigned char)(w->bitbuf & 0xffU));
        w->bitbuf >>= 8;
        w->bitcnt -= 8;
    }
}

static uint32_t oa_png_revbits(uint32_t x, int n) {
    uint32_t r = 0;
    for (int i = 0; i < n; i++) {
        r = (r << 1) | (x & 1U);
        x >>= 1;
    }
    return r;
}

static void oa_png_bw_huff(OaPngBitWriter *w, uint32_t code, int n) {
    oa_png_bw_bits(w, oa_png_revbits(code, n), n);
}

static const unsigned short oa_png_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char oa_png_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
    2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short oa_png_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
    6145, 8193, 12289, 16385, 24577
};
static const unsigned char oa_png_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static size_t oa_png_deflate_fixed(const unsigned char *data, size_t len,
                                   unsigned char *out, size_t cap) {
    OaPngBitWriter w;
    oa_png_bw_init(&w, out, cap);
    oa_png_bw_byte(&w, 0x78); /* zlib header */
    oa_png_bw_byte(&w, 0x01);
    oa_png_bw_bits(&w, 1, 1); /* BFINAL */
    oa_png_bw_bits(&w, 1, 2); /* BTYPE = fixed Huffman */
    memset(g_oa_png_head, 0xff, sizeof(g_oa_png_head));
    size_t i = 0;
    while (i < len) {
        int best_len = 0;
        size_t best_dist = 0;
        if (i + 3 <= len) {
            uint32_t h = oa_png_hash3(data + i);
            for (int k = 0; k < OA_PNG_HASH_CHAIN; k++) {
                int32_t prev = g_oa_png_head[h][k];
                if (prev < 0) {
                    break;
                }
                size_t dist = i - (size_t)prev;
                if (dist == 0 || dist > 32768) {
                    continue;
                }
                size_t max = len - i;
                if (max > 258) {
                    max = 258;
                }
                size_t l = 0;
                while (l < max && data[(size_t)prev + l] == data[i + l]) {
                    l++;
                }
                if (l >= 3 && (int)l > best_len) {
                    best_len = (int)l;
                    best_dist = dist;
                    if (l >= 128) {
                        break;
                    }
                }
            }
            oa_png_hash_insert(i, data, len);
        }
        if (best_len >= 3) {
            int lc = 0;
            while (lc < 28 && oa_png_len_base[lc + 1] <= best_len) {
                lc++;
            }
            int sym = 257 + lc;
            if (sym <= 279) {
                oa_png_bw_huff(&w, (uint32_t)(sym - 256), 7);
            } else {
                oa_png_bw_huff(&w, (uint32_t)(0xc0 + sym - 280), 8);
            }
            if (oa_png_len_extra[lc]) {
                oa_png_bw_bits(&w,
                    (uint32_t)(best_len - oa_png_len_base[lc]),
                    oa_png_len_extra[lc]);
            }
            int dc = 0;
            while (dc < 29 && oa_png_dist_base[dc + 1] <= best_dist) {
                dc++;
            }
            oa_png_bw_huff(&w, (uint32_t)dc, 5);
            if (oa_png_dist_extra[dc]) {
                oa_png_bw_bits(&w,
                    (uint32_t)(best_dist - oa_png_dist_base[dc]),
                    oa_png_dist_extra[dc]);
            }
            size_t end = i + (size_t)best_len;
            for (size_t j = i + 1; j < end && j + 3 <= len; j += 2) {
                oa_png_hash_insert(j, data, len);
            }
            i = end;
        } else {
            int v = data[i];
            if (v <= 143) {
                oa_png_bw_huff(&w, (uint32_t)(0x30 + v), 8);
            } else {
                oa_png_bw_huff(&w, (uint32_t)(0x190 + v - 144), 9);
            }
            i++;
        }
        if (w.overflow) {
            return 0;
        }
    }
    oa_png_bw_huff(&w, 0, 7); /* end of block */
    if (w.bitcnt) {
        oa_png_bw_byte(&w, (unsigned char)(w.bitbuf & 0xffU));
    }
    uint32_t ad = oa_png_adler32(data, len);
    unsigned char ab[4];
    oa_png_put_be32(ab, ad);
    for (int i2 = 0; i2 < 4; i2++) {
        oa_png_bw_byte(&w, ab[i2]);
    }
    return w.overflow ? 0 : w.len;
}

static int oa_png_save_fast(const char *path, int width, int height) {
    if (!path || width <= 0 || height <= 0 || !g_fb) {
        return -1;
    }
    if (screenshot_mkdir_for_file(path) != 0) {
        return -2;
    }
    size_t row_bytes = (size_t)width * 4U + 1U;
    size_t raw_len = row_bytes * (size_t)height;
    unsigned char *raw = (unsigned char *)malloc(raw_len);
    if (!raw) {
        return -1;
    }
    for (int y = 0; y < height; y++) {
        unsigned char *dst = raw + (size_t)y * row_bytes;
        const uint32_t *src = g_fb + (size_t)y * (size_t)g_stride;
        const uint32_t *up = y > 0
            ? g_fb + (size_t)(y - 1) * (size_t)g_stride : NULL;
        dst[0] = 2; /* PNG filter: Up */
        for (int x = 0; x < width; x++) {
            uint32_t px = src[x];
            unsigned char r = (unsigned char)((px >> 16) & 0xffU);
            unsigned char g = (unsigned char)((px >> 8) & 0xffU);
            unsigned char b = (unsigned char)(px & 0xffU);
            unsigned char a = 255;
            if (up) {
                uint32_t ux = up[x];
                r = (unsigned char)(r - (unsigned char)((ux >> 16) & 0xffU));
                g = (unsigned char)(g - (unsigned char)((ux >> 8) & 0xffU));
                b = (unsigned char)(b - (unsigned char)(ux & 0xffU));
                a = 0; /* Up filter: 255 - 255 */
            }
            unsigned char *p = dst + 1 + (size_t)x * 4U;
            p[0] = r;
            p[1] = g;
            p[2] = b;
            p[3] = a;
        }
    }
    size_t cap = 57U + raw_len + raw_len / 8U + 4096U;
    unsigned char *png = (unsigned char *)malloc(cap);
    if (!png) {
        free(raw);
        return -1;
    }
    oa_png_crc_setup();
    size_t zlen = oa_png_deflate_fixed(raw, raw_len, png + 41, cap - 57U);
    free(raw);
    if (zlen == 0) {
        free(png);
        return -1;
    }
    static const unsigned char signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    memcpy(png, signature, 8);
    oa_png_put_be32(png + 8, 13);
    memcpy(png + 12, "IHDR", 4);
    oa_png_put_be32(png + 16, (uint32_t)width);
    oa_png_put_be32(png + 20, (uint32_t)height);
    png[24] = 8; /* bit depth */
    png[25] = 6; /* RGBA */
    png[26] = 0;
    png[27] = 0;
    png[28] = 0;
    uint32_t crc = 0xffffffffU;
    crc = oa_png_crc_update(crc, png + 12, 17);
    crc ^= 0xffffffffU;
    oa_png_put_be32(png + 29, crc);
    oa_png_put_be32(png + 33, (uint32_t)zlen);
    memcpy(png + 37, "IDAT", 4);
    crc = 0xffffffffU;
    crc = oa_png_crc_update(crc, png + 37, 4);
    crc = oa_png_crc_update(crc, png + 41, zlen);
    crc ^= 0xffffffffU;
    oa_png_put_be32(png + 41 + zlen, crc);
    unsigned char *iend = png + 45 + zlen;
    oa_png_put_be32(iend, 0);
    memcpy(iend + 4, "IEND", 4);
    oa_png_put_be32(iend + 8, 0xae426082U);
    size_t total = 57U + zlen;
    FILE *f = fopen(path, "wb");
    if (!f) {
        free(png);
        return -1;
    }
    int rc = (fwrite(png, 1, total, f) == total) ? 0 : -1;
    if (fclose(f) != 0) {
        rc = -1;
    }
    free(png);
    if (rc == 0) {
        printf("screenshot: saved %s (%dx%d)\n", path, width, height);
    } else {
        printf("screenshot: failed to write %s\n", path);
    }
    return rc;
}

int backend_screenshot(const char *path) {
    if (!yui_backend_ready() || !path || !path[0]) {
        return -1;
    }
    return oa_png_save_fast(path, g_fb_w, g_fb_h);
}

void backend_tick(Layer *ui_root) {
    if (!ui_root) {
        return;
    }
    oa_yui_backend_poll_and_dispatch(ui_root);
    for (int i = 0; i < g_update_callback_count; i++) {
        if (g_update_callbacks[i]) {
            g_update_callbacks[i]();
        }
    }
    if (game_update) {
        game_update(-1.0f);
    }
    if (g_render_mode == YUI_RENDER_MODE_FULL) {
        backend_render_clear_color(30, 30, 30, 255);
    }
    perf_frame_begin();
    perf_render_tree_begin();
    if (game_render) {
        game_render();
    }
    render_layer(ui_root);
    perf_render_tree_end();
    popup_manager_render();
    perf_frame_end();
    backend_render_present();
}

void backend_run(Layer *ui_root) {
    g_ui_root = ui_root;
    g_running = 1;
    while (g_running) {
        backend_tick(ui_root);
        if (g_auto_frames >= 0) {
            if (g_auto_frames == 0) {
                g_running = 0;
            } else {
                g_auto_frames--;
            }
        }
    }
}

uint32_t backend_get_caps(void) {
    return (uint32_t)(BACKEND_CAP_CLIP | BACKEND_CAP_ROUND_RECT |
                      BACKEND_CAP_BACKDROP | BACKEND_CAP_CLIPBOARD |
                      BACKEND_CAP_IME | BACKEND_CAP_SCREENSHOT);
}

uint32_t backend_color_to_pixel(Color c, int color_depth) {
    if (color_depth == 32) {
        return ((uint32_t)c.a << 24) | ((uint32_t)c.r << 16) |
               ((uint32_t)c.g << 8) | (uint32_t)c.b;
    }
    if (color_depth == 16) {
        return (uint32_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
    }
    return c.r;
}

#define OA_YUI_CLIP_STACK_MAX 32
static Rect g_clip_stack[OA_YUI_CLIP_STACK_MAX];
static int g_clip_depth;

void backend_clip_push(Rect *clip) {
    if (!clip || g_clip_depth >= OA_YUI_CLIP_STACK_MAX) {
        return;
    }
    g_clip_stack[g_clip_depth++] = *clip;
}

void backend_clip_pop(Rect *prev) {
    if (g_clip_depth <= 0) {
        if (prev) {
            memset(prev, 0, sizeof(*prev));
        }
        return;
    }
    g_clip_depth--;
    if (prev) {
        *prev = g_clip_stack[g_clip_depth];
    }
}
