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

#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "event.h"
#include "layer.h"
#include "layer_update.h"
#include "layout.h"
#include "popup_manager.h"
#include "render.h"
#include "yui_backend.h"

#define OA_YUI_MAX_CLICK_HANDLERS 16
#define OA_YUI_TEXT_MAX 32

typedef struct {
    Layer *layer;
    oa_yui_click_fn fn;
    void *user;
} oa_yui_click_t;

static Layer *g_root;
static oa_yui_click_t g_clicks[OA_YUI_MAX_CLICK_HANDLERS];
static int g_click_count;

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

static int init_from_json(const char *json, int width, int height) {
    if (!json || width <= 0 || height <= 0) {
        return -22;
    }
    if (backend_init() != 0) {
        return -1;
    }
    popup_manager_init();
    cJSON *doc = parse_json_string(json);
    if (!doc) {
        return -2;
    }
    g_root = layer_create_from_json(doc, NULL);
    cJSON_Delete(doc);
    if (!g_root) {
        return -2;
    }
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
    layout_layer(g_root);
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

int oa_yui_init_backend(const char *json, oa_yui_backend_t backend,
                        int width, int height, void *framebuffer,
                        unsigned long framebuffer_bytes,
                        const char *display_name, const char *title) {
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
    rc = init_from_json(json, layout_w, layout_h);
    if (rc != 0) {
        oa_yui_backend_close();
        return rc;
    }
    g_current_backend = backend;
    return 0;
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

void oa_yui_render(void) {
    if (!g_root) {
        return;
    }
    mark_tree_dirty(g_root);
    render_request_full_redraw(g_root);
    render_layer(g_root);
    popup_manager_render();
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

void oa_yui_shutdown(void) {
    clear_clicks();
    if (g_root) {
        popup_manager_cleanup();
        destroy_layer(g_root);
        g_root = NULL;
    }
    backend_quit();
    g_current_backend = OA_YUI_BACKEND_NONE;
    clear_saved_backends();
}
