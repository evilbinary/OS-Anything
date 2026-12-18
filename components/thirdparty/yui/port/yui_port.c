/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * OS-Anything integration layer for third-party YUI: binds framebuffer /
 * display.v1, parses JSON into the upstream Layer tree, renders frames and
 * dispatches pointer events / click callbacks.
 */

#include "yui_port.h"

#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "event.h"
#include "layer.h"
#include "layout.h"
#include "popup_manager.h"
#include "render.h"
#include "yui_backend.h"

#define OA_YUI_MAX_CLICK_HANDLERS 16

typedef struct {
    Layer *layer;
    oa_yui_click_fn fn;
    void *user;
} oa_yui_click_t;

static Layer *g_root;
static oa_yui_click_t g_clicks[OA_YUI_MAX_CLICK_HANDLERS];
static int g_click_count;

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

int oa_yui_init(const char *json, int width, int height, void *framebuffer,
                unsigned long framebuffer_bytes) {
    if (!json || !framebuffer || width <= 0 || height <= 0 ||
        framebuffer_bytes < (unsigned long)width * (unsigned long)height * 4UL) {
        return -22;
    }
    if (g_root) {
        oa_yui_shutdown();
    }
    clear_clicks();
    int rc = oa_yui_backend_set_memory(framebuffer, width, height, width);
    if (rc != 0) {
        return rc;
    }
    rc = init_from_json(json, width, height);
    if (rc != 0) {
        oa_yui_backend_close();
        return rc;
    }
    return 0;
}

int oa_yui_init_display(const char *json, const char *display_name) {
    if (!json) {
        return -22;
    }
    if (g_root) {
        oa_yui_shutdown();
    }
    clear_clicks();
    int rc = oa_yui_backend_open_display(display_name);
    if (rc != 0) {
        return rc;
    }
    int width = 0;
    int height = 0;
    backend_get_windowsize(&width, &height);
    rc = init_from_json(json, width, height);
    if (rc != 0) {
        oa_yui_backend_close();
        return rc;
    }
    return 0;
}

void oa_yui_render(void) {
    if (!g_root) {
        return;
    }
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
}
