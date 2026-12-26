/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * OS-Anything integration layer for third-party YUI: binds framebuffer /
 * display.v1 / xclient, parses JSON into the upstream Layer tree, renders
 * frames, dispatches pointer events / click callbacks, and supports switching
 * backends at runtime without rebuilding or re-parsing the UI tree.
 */

#include "yui_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "event.h"
#include "layer.h"
#include "layer_update.h"
#include "layout.h"
#include "popup_manager.h"
#include "render.h"
#include "tab_component.h"
#include "theme.h"
#include "theme_manager.h"
#include "js_module.h"
#include "yui_backend.h"
#include "libuser.h"

void backend_render_texture_rounded(Texture *texture, const Rect *srcrect,
                                    const Rect *dstrect, int radius);

#define OA_YUI_MAX_CLICK_HANDLERS 32
#define OA_YUI_TEXT_MAX 32

typedef struct {
    Layer *layer;
    oa_yui_click_fn fn;
    void *user;
} oa_yui_click_t;

static Layer *g_root;
static oa_yui_click_t g_clicks[OA_YUI_MAX_CLICK_HANDLERS];
static int g_click_count;
static oa_yui_pre_present_fn g_pre_present;
static void *g_pre_present_user;

/* Saved backend configuration for live switching. */
static oa_yui_backend_t g_current_backend = OA_YUI_BACKEND_NONE;
static void *g_memory_fb;
static unsigned long g_memory_bytes;
static int g_memory_w;
static int g_memory_h;
static int g_has_memory;
static char g_display_name[OA_YUI_TEXT_MAX];
static int g_has_display_name;
static char g_window_title[OA_YUI_TEXT_MAX];
static int g_window_w;
static int g_window_h;

static void copy_text(char *dst, unsigned long cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    unsigned long i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static void mark_tree_dirty(Layer *layer) {
    if (!layer) {
        return;
    }
    layer->dirty_flags = DIRTY_ALL;
    if (layer->children) {
        for (int i = 0; i < layer->child_count; i++) {
            mark_tree_dirty(layer->children[i]);
        }
    }
    if (layer->sub) {
        mark_tree_dirty(layer->sub);
    }
    if (layer->type == TAB && layer->component) {
        TabComponent *tabs = (TabComponent *)layer->component;
        for (int i = 0; i < tabs->tab_count; i++) {
            mark_tree_dirty(tabs->tabs[i].content_layer);
        }
    }
}

static void clear_saved_backends(void) {
    g_current_backend = OA_YUI_BACKEND_NONE;
    g_memory_fb = NULL;
    g_memory_bytes = 0;
    g_memory_w = 0;
    g_memory_h = 0;
    g_has_memory = 0;
    g_display_name[0] = 0;
    g_has_display_name = 0;
    copy_text(g_window_title, sizeof(g_window_title), "YUI");
    g_window_w = 0;
    g_window_h = 0;
}

static int remember_memory(int width, int height, void *framebuffer,
                           unsigned long framebuffer_bytes) {
    if (!framebuffer || width <= 0 || height <= 0 ||
        framebuffer_bytes <
            (unsigned long)width * (unsigned long)height * 4UL) {
        return -22;
    }
    g_memory_fb = framebuffer;
    g_memory_bytes = framebuffer_bytes;
    g_memory_w = width;
    g_memory_h = height;
    g_has_memory = 1;
    return 0;
}

static void *click_trampoline(void *data) {
    Layer *layer = (Layer *)data;
    if (!layer) {
        return NULL;
    }
    for (int i = 0; i < g_click_count; i++) {
        if (g_clicks[i].layer == layer) {
            if (g_clicks[i].fn) {
                g_clicks[i].fn(layer->id, g_clicks[i].user);
            }
            return NULL;
        }
    }
    return NULL;
}

static void clear_clicks(void) {
    g_click_count = 0;
    memset(g_clicks, 0, sizeof(g_clicks));
}

static void rounded_image_render(Layer *layer) {
    if (!layer) {
        return;
    }
    if (layer->source && layer->source[0] && !layer->texture) {
        load_textures(layer);
    }
    if (!layer->texture) {
        return;
    }
    if (layer->radius > 0) {
        backend_render_texture_rounded(layer->texture, NULL, &layer->rect,
                                       layer->radius);
    } else {
        backend_render_text_copy(layer->texture, NULL, &layer->rect);
    }
}

static void install_rounded_image_renderers(Layer *layer) {
    if (!layer) {
        return;
    }
    if (layer->type == IMAGE && layer->radius > 0) {
        layer->render = rounded_image_render;
    }
    if (layer->children) {
        for (int i = 0; i < layer->child_count; i++) {
            install_rounded_image_renderers(layer->children[i]);
        }
    }
    if (layer->sub) {
        install_rounded_image_renderers(layer->sub);
    }
}

static int init_from_json(const char *json, int width, int height,
                          const char *json_path) {
    if (!json || width <= 0 || height <= 0) {
        return -22;
    }
    if (backend_init() != 0) {
        return -1;
    }
    popup_manager_init();
    if (js_module_init() != 0) {
        fprintf(stderr, "[yui-port] JavaScript engine init failed\n");
        return -1;
    }
    cJSON *doc = parse_json_string(json);
    if (!doc) {
        return -2;
    }
    g_root = layer_create_from_json(doc, NULL);
    if (!g_root) {
        cJSON_Delete(doc);
        return -2;
    }
    js_module_init_layer(g_root);
    if (g_root->rect.w <= 0) {
        g_root->rect.w = width;
    }
    if (g_root->rect.h <= 0) {
        g_root->rect.h = height;
    }
    if (!g_root->font) {
        g_root->font = (Font *)malloc(sizeof(Font));
        if (g_root->font) {
            memset(g_root->font, 0, sizeof(Font));
            strcpy(g_root->font->path, "builtin.ttf");
            g_root->font->size = 16;
            strcpy(g_root->font->weight, "normal");
        }
    }
    if (g_root->font && g_root->font->size <= 0) {
        g_root->font->size = 16;
    }
    load_all_fonts(g_root);
    load_textures(g_root);
    if (json_path && json_path[0]) {
        int js_loaded = js_module_load_from_json(doc, json_path, 0);
        printf("[yui-js] loaded=%d path=%s\n", js_loaded, json_path);
    }
    cJSON_Delete(doc);
    layout_layer(g_root);
    install_rounded_image_renderers(g_root);
    backend_set_ui_root(g_root);
    return 0;
}

/* Open/activate one saved backend.  backend_* handles closing the previous
 * backend before installing the new one. */
static int apply_backend(oa_yui_backend_t backend) {
    switch (backend) {
        case OA_YUI_BACKEND_MEMORY:
            if (!g_has_memory) {
                return -22;
            }
            return oa_yui_backend_set_memory(g_memory_fb, g_memory_w,
                                             g_memory_h, g_memory_w);
        case OA_YUI_BACKEND_DISPLAY:
            return oa_yui_backend_open_display(g_has_display_name
                                                   ? g_display_name
                                                   : NULL);
        case OA_YUI_BACKEND_XCLIENT:
            if (g_window_w <= 0 || g_window_h <= 0) {
                return -22;
            }
            return oa_yui_backend_open_xclient(
                g_window_w, g_window_h,
                g_window_title[0] ? g_window_title : "YUI");
        default:
            return -22;
    }
}

static int init_backend_impl(const char *json, oa_yui_backend_t backend,
                             int width, int height, void *framebuffer,
                             unsigned long framebuffer_bytes,
                             const char *display_name, const char *title,
                             const char *json_path) {
    if (!json || backend == OA_YUI_BACKEND_NONE) {
        return -22;
    }
    if (g_root) {
        oa_yui_shutdown();
    }
    clear_clicks();
    clear_saved_backends();

    /* Remember optional companion backends first so a failed primary open
     * leaves no partial state and live switching has all configuration. */
    if (title && title[0]) {
        copy_text(g_window_title, sizeof(g_window_title), title);
    }
    if (backend == OA_YUI_BACKEND_MEMORY) {
        if (remember_memory(width, height, framebuffer, framebuffer_bytes) !=
            0) {
            return -22;
        }
        g_window_w = width;
        g_window_h = height;
    } else if (framebuffer && width > 0 && height > 0) {
        (void)remember_memory(width, height, framebuffer, framebuffer_bytes);
    }
    if (display_name) {
        copy_text(g_display_name, sizeof(g_display_name), display_name);
        g_has_display_name = 1;
    }
    if (backend == OA_YUI_BACKEND_XCLIENT) {
        if (width <= 0 || height <= 0) {
            return -22;
        }
        g_window_w = width;
        g_window_h = height;
    }

    int rc = apply_backend(backend);
    if (rc != 0) {
        oa_yui_backend_close();
        return rc;
    }
    int layout_w = 0;
    int layout_h = 0;
    backend_get_windowsize(&layout_w, &layout_h);
    if (layout_w <= 0 || layout_h <= 0) {
        oa_yui_backend_close();
        return -22;
    }
    if (g_window_w <= 0 || g_window_h <= 0) {
        g_window_w = layout_w;
        g_window_h = layout_h;
    }
    rc = init_from_json(json, layout_w, layout_h, json_path);
    if (rc != 0) {
        oa_yui_backend_close();
        return rc;
    }
    g_current_backend = backend;
    return 0;
}

int oa_yui_init_backend(const char *json, oa_yui_backend_t backend,
                        int width, int height, void *framebuffer,
                        unsigned long framebuffer_bytes,
                        const char *display_name, const char *title) {
    return init_backend_impl(json, backend, width, height, framebuffer,
                             framebuffer_bytes, display_name, title, NULL);
}

int oa_yui_init(const char *json, int width, int height, void *framebuffer,
                unsigned long framebuffer_bytes) {
    return oa_yui_init_backend(json, OA_YUI_BACKEND_MEMORY, width, height,
                               framebuffer, framebuffer_bytes, NULL, NULL);
}

int oa_yui_init_display(const char *json, const char *display_name) {
    return oa_yui_init_backend(json, OA_YUI_BACKEND_DISPLAY, 0, 0, NULL, 0,
                               display_name, NULL);
}

int oa_yui_init_xclient(const char *json, int width, int height,
                        const char *title) {
    return oa_yui_init_backend(json, OA_YUI_BACKEND_XCLIENT, width, height,
                               NULL, 0, NULL, title);
}

int oa_yui_switch_backend(oa_yui_backend_t backend) {
    if (!g_root || backend == OA_YUI_BACKEND_NONE) {
        return -22;
    }
    if (g_current_backend == backend) {
        return 0;
    }
    oa_yui_backend_t old = g_current_backend;
    int rc = apply_backend(backend);
    if (rc != 0) {
        /* Restore the previous backend when possible; report the failure of
         * the requested switch, not the rollback attempt. */
        int restored = apply_backend(old);
        g_current_backend =
            restored == 0 ? old : (oa_yui_backend_t)oa_yui_backend_mode();
        return rc;
    }
    g_current_backend = backend;
    mark_tree_dirty(g_root);
    render_request_full_redraw(g_root);
    return 0;
}

int oa_yui_set_backend(oa_yui_backend_t backend) {
    return oa_yui_switch_backend(backend);
}

int oa_yui_current_backend(void) {
    return (int)g_current_backend;
}

int oa_yui_set_fullscreen(int fullscreen) {
    return oa_yui_backend_set_fullscreen(fullscreen ? 1 : 0);
}

const char *oa_yui_backend_name(oa_yui_backend_t backend) {
    switch (backend) {
        case OA_YUI_BACKEND_MEMORY:
            return "memory";
        case OA_YUI_BACKEND_DISPLAY:
            return "display";
        case OA_YUI_BACKEND_XCLIENT:
            return "xclient";
        case OA_YUI_BACKEND_NONE:
            return "none";
        default:
            return "unknown";
    }
}

int oa_yui_poll_events(oa_yui_input_event_t *events, int max_events) {
    if (!events || max_events <= 0) {
        return -22;
    }
    int count = 0;
    while (count < max_events) {
        int rc = oa_yui_backend_poll_event(&events[count]);
        if (rc < 0) {
            return count > 0 ? count : rc;
        }
        if (rc == 0) {
            break;
        }
        count++;
    }
    return count;
}

int oa_yui_poll_event(oa_yui_input_event_t *event) {
    if (!event) {
        return -22;
    }
    return oa_yui_poll_events(event, 1);
}

void oa_yui_set_pre_present(oa_yui_pre_present_fn fn, void *user) {
    g_pre_present = fn;
    g_pre_present_user = user;
}

int oa_yui_set_root_offset(int x, int y) {
    if (!g_root) {
        return -22;
    }
    g_root->rect.x = x;
    g_root->rect.y = y;
    layout_layer(g_root);
    mark_tree_dirty(g_root);
    render_request_full_redraw(g_root);
    return 0;
}

int oa_yui_draw_text_centered(const char *font_path, int font_size,
                              const char *text, int cx, int cy,
                              unsigned int rgb) {
    if (!g_root || !font_path || !font_path[0] || !text || !text[0] ||
        font_size <= 0) {
        return -22;
    }
    DFont *font = backend_load_font((char *)font_path, font_size);
    if (!font) {
        return -2;
    }
    Color color;
    color.r = (unsigned char)((rgb >> 16) & 0xFFU);
    color.g = (unsigned char)((rgb >> 8) & 0xFFU);
    color.b = (unsigned char)(rgb & 0xFFU);
    color.a = 0xFFU;
    Texture *tex = backend_render_texture(font, text, color);
    if (!tex) {
        return -5;
    }
    int tw = 0, th = 0;
    (void)backend_query_texture(tex, NULL, NULL, &tw, &th);
    if (tw <= 0 || th <= 0) {
        backend_render_text_destroy(tex);
        return -5;
    }
    Rect prev_clip;
    backend_render_get_clip_rect(&prev_clip);
    Rect full = {0, 0, g_window_w > 0 ? g_window_w : tw,
                g_window_h > 0 ? g_window_h : th};
    backend_render_set_clip_rect(&full);
    Rect src = {0, 0, tw, th};
    Rect dst = {cx - tw / 2, cy - th / 2, tw, th};
    backend_render_text_copy(tex, &src, &dst);
    backend_render_set_clip_rect(&prev_clip);
    backend_render_text_destroy(tex);
    return 0;
}

void oa_yui_render(void) {
    if (!g_root) {
        return;
    }
    mark_tree_dirty(g_root);
    render_request_full_redraw(g_root);
    render_layer(g_root);
    popup_manager_render();
    if (g_pre_present) {
        g_pre_present(g_pre_present_user);
    }
    backend_render_present();
}

void oa_yui_render_dirty(void) {
    if (!g_root) {
        return;
    }
    render_layer(g_root);
    popup_manager_render();
    if (g_pre_present) {
        g_pre_present(g_pre_present_user);
    }
    backend_render_present();
}

int oa_yui_on_click(const char *id, oa_yui_click_fn fn, void *user) {
    if (!g_root || !id || !id[0] || !fn) {
        return -22;
    }
    Layer *layer = find_layer_by_id(g_root, id);
    if (!layer) {
        return -2;
    }
    if (!layer->event) {
        layer->event = (Event *)calloc(1, sizeof(Event));
        if (!layer->event) {
            return -12;
        }
    }
    layer->event->click = click_trampoline;
    strncpy(layer->event->click_name, "osa_click",
            sizeof(layer->event->click_name) - 1);
    for (int i = 0; i < g_click_count; i++) {
        if (g_clicks[i].layer == layer) {
            g_clicks[i].fn = fn;
            g_clicks[i].user = user;
            return 0;
        }
    }
    if (g_click_count >= OA_YUI_MAX_CLICK_HANDLERS) {
        return -12;
    }
    g_clicks[g_click_count].layer = layer;
    g_clicks[g_click_count].fn = fn;
    g_clicks[g_click_count].user = user;
    g_click_count++;
    return 0;
}

int oa_yui_tap(int x, int y) {
    if (!g_root) {
        return 0;
    }
    PointerEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.device = POINTER_DEVICE_MOUSE;
    ev.button = 1;
    ev.pointer_id = 0;
    ev.finger_count = 1;
    ev.x = x;
    ev.y = y;
    ev.phase = POINTER_DOWN;
    int down = handle_pointer_event(g_root, &ev);
    ev.phase = POINTER_UP;
    int up = handle_pointer_event(g_root, &ev);
    return (down || up) ? 1 : 0;
}

int oa_yui_layer_rect(const char *id, int *x, int *y, int *w, int *h) {
    if (!g_root || !id) {
        return -22;
    }
    Layer *layer = find_layer_by_id(g_root, id);
    if (!layer) {
        return -2;
    }
    if (x) {
        *x = layer->rect.x;
    }
    if (y) {
        *y = layer->rect.y;
    }
    if (w) {
        *w = layer->rect.w;
    }
    if (h) {
        *h = layer->rect.h;
    }
    return 0;
}

uint32_t oa_yui_checksum(void) {
    return oa_yui_backend_checksum();
}

int oa_yui_screenshot_ppm(oa_yui_write_fn write, void *ctx) {
    return oa_yui_backend_screenshot_ppm(write, ctx);
}

static char *read_text_file(const char *path, unsigned long *out_len) {
    if (!path || !path[0]) {
        return NULL;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len) {
        *out_len = (unsigned long)got;
    }
    return buf;
}

int oa_yui_read_json_size(const char *json_path, int *width, int *height) {
    if (!json_path || !width || !height) {
        return -22;
    }
    char *json = read_text_file(json_path, NULL);
    if (!json) {
        return -2;
    }
    cJSON *doc = parse_json_string(json);
    free(json);
    if (!doc) {
        return -2;
    }
    int rc = -2;
    cJSON *size = cJSON_GetObjectItem(doc, "size");
    if (size && cJSON_IsArray(size) && cJSON_GetArraySize(size) >= 2) {
        cJSON *w = cJSON_GetArrayItem(size, 0);
        cJSON *h = cJSON_GetArrayItem(size, 1);
        if (w && cJSON_IsNumber(w) && h && cJSON_IsNumber(h) &&
            w->valueint > 0 && h->valueint > 0) {
            *width = w->valueint;
            *height = h->valueint;
            rc = 0;
        }
    }
    cJSON_Delete(doc);
    return rc;
}

static int read_theme_mode_file(const char *path, char *out, unsigned long cap) {
    if (!path || !out || cap == 0) {
        return -22;
    }
    char *txt = read_text_file(path, NULL);
    if (!txt) {
        return -2;
    }
    cJSON *doc = parse_json_string(txt);
    free(txt);
    if (!doc) {
        return -2;
    }
    int rc = -2;
    cJSON *mode = cJSON_GetObjectItem(doc, "themeMode");
    if (mode && cJSON_IsString(mode) && mode->valuestring &&
        (strcmp(mode->valuestring, "dark") == 0 ||
         strcmp(mode->valuestring, "light") == 0)) {
        copy_text(out, cap, mode->valuestring);
        rc = 0;
    }
    cJSON_Delete(doc);
    return rc;
}

int oa_yui_read_theme_mode(const char *config_path, char *out,
                           unsigned long cap) {
    if (!out || cap == 0) {
        return -22;
    }
    out[0] = '\0';
    char user_cfg[96];
    if (oa_user_home_path(user_cfg, sizeof(user_cfg),
                          "yui-shell-config.json") == 0 &&
        read_theme_mode_file(user_cfg, out, cap) == 0) {
        return 0;
    }
    if (config_path && read_theme_mode_file(config_path, out, cap) == 0) {
        return 0;
    }
    copy_text(out, cap, "dark");
    return -2;
}

int oa_yui_init_file_backend(const char *json_path, oa_yui_backend_t backend,
                             int width, int height, void *framebuffer,
                             unsigned long framebuffer_bytes,
                             const char *display_name, const char *title) {
    char *json = read_text_file(json_path, NULL);
    if (!json) {
        return -2;
    }
    int rc = init_backend_impl(json, backend, width, height, framebuffer,
                               framebuffer_bytes, display_name, title,
                               json_path);
    free(json);
    return rc;
}

int oa_yui_init_file(const char *json_path, int width, int height,
                     void *framebuffer, unsigned long framebuffer_bytes) {
    return oa_yui_init_file_backend(json_path, OA_YUI_BACKEND_MEMORY, width,
                                    height, framebuffer, framebuffer_bytes,
                                    NULL, NULL);
}

int oa_yui_dispatch_event(const oa_yui_input_event_t *event) {
    if (!g_root || !event) {
        return -22;
    }
    return oa_yui_backend_dispatch_event(g_root, event);
}

int oa_yui_pointer_move(int x, int y) {
    oa_yui_input_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = 1U; /* xclient MOUSE_MOVE */
    ev.x = x;
    ev.y = y;
    return oa_yui_dispatch_event(&ev);
}

int oa_yui_mouse_button(int x, int y, unsigned int button, int pressed) {
    oa_yui_input_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? 2U : 3U; /* xclient MOUSE_DOWN / UP */
    ev.x = x;
    ev.y = y;
    ev.button = button;
    return oa_yui_dispatch_event(&ev);
}

int oa_yui_wheel(int x, int y, int delta) {
    oa_yui_input_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = 4U; /* xclient MOUSE_WHEEL */
    ev.x = x;
    ev.y = y;
    ev.wheel = delta;
    return oa_yui_dispatch_event(&ev);
}

int oa_yui_key_event(unsigned int keycode, int pressed, unsigned int mods,
                     unsigned int ch) {
    oa_yui_input_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? 5U : 6U; /* xclient KEY_DOWN / KEY_UP */
    ev.keycode = keycode;
    ev.pressed = pressed ? 1U : 0U;
    ev.mods = mods;
    ev.ch = ch ? ch : keycode;
    return oa_yui_dispatch_event(&ev);
}

int oa_yui_text_input(const char *text) {
    if (!g_root || !text) {
        return -22;
    }
    int sent = 0;
    for (const char *p = text; *p; p++) {
        KeyEvent ke;
        memset(&ke, 0, sizeof(ke));
        ke.type = KEY_EVENT_TEXT_INPUT;
        ke.data.text.text[0] = *p;
        ke.data.text.text[1] = '\0';
        handle_key_event(g_root, &ke);
        sent++;
    }
    return sent;
}

int oa_yui_pump_events(void) {
    if (!g_root) {
        return -22;
    }
    return oa_yui_backend_poll_and_dispatch(g_root);
}

void oa_yui_tick(void) {
    if (g_root) {
        backend_tick(g_root);
    }
}

int oa_yui_update_json(const char *json) {
    if (!g_root || !json) {
        return -22;
    }
    return yui_update(g_root, json);
}

int oa_yui_load_theme(const char *path) {
    if (!path || !path[0]) {
        return -22;
    }
    Theme *theme = theme_manager_load_theme(path);
    return theme ? 0 : -2;
}

int oa_yui_set_theme(const char *name) {
    if (!name || !name[0]) {
        return -22;
    }
    if (!theme_manager_set_current(name)) {
        return -2;
    }
    if (g_root) {
        theme_manager_apply_to_tree(g_root);
        mark_tree_dirty(g_root);
        render_request_full_redraw(g_root);
        layout_layer(g_root);
    }
    return 0;
}

const char *oa_yui_theme_name(void) {
    Theme *theme = theme_manager_get_current();
    return theme ? theme->name : "";
}

int oa_yui_screenshot_png(const char *path) {
    if (!path || !path[0]) {
        return -22;
    }
    return backend_screenshot(path);
}

uint32_t oa_yui_pixel(int x, int y) {
    return oa_yui_backend_pixel(x, y);
}

unsigned long oa_yui_count_color(uint32_t rgb) {
    return oa_yui_backend_count_color(rgb);
}

struct Layer *oa_yui_root(void) {
    return g_root;
}

struct Layer *oa_yui_find_layer(const char *id) {
    if (!g_root || !id) {
        return NULL;
    }
    return find_layer_by_id(g_root, id);
}

void oa_yui_shutdown(void) {
    clear_clicks();
    g_pre_present = NULL;
    g_pre_present_user = NULL;
    js_module_cleanup();
    if (g_root) {
        popup_manager_cleanup();
        destroy_layer(g_root);
        g_root = NULL;
    }
    backend_quit();
    g_current_backend = OA_YUI_BACKEND_NONE;
    clear_saved_backends();
}
