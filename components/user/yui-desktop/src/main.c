/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * YUI desktop demo / verification app for the yui-desktop-qemu profile.
 * Runs a full YUI 26-component desktop UI in an EL0 xserver window (memory
 * framebuffer fallback when xserver is unavailable), exercises the built-in
 * YUI theme, pointer/keyboard/text/wheel events, tabs, dialog popups, image
 * loading, TTF text, terminal and PNG screenshot.
 */

#include "libuser.h"
#include "yui_port.h"

#include "backend.h"
#include "focus.h"
#include "layer.h"
#include "layer_update.h"
#include "checkbox_component.h"
#include "dialog_component.h"
#include "input_component.h"
#include "radiobox_component.h"
#include "slider_component.h"
#include "tab_component.h"
#include "terminal_component.h"

#include <stdlib.h>
#include <string.h>

#define UI_W 760
#define UI_H 540

static uint32_t *g_mem_fb;
static int g_clicks;

static void log_write_all(const char *text, unsigned long len) {
    while (len > 0) {
        long n = oa_write(1, text, len);
        if (n > 0) {
            text += n;
            len -= (unsigned long)n;
        } else {
            oa_sleep_ms(1);
        }
    }
}

static void log_line(const char *text) {
    if (!text) {
        return;
    }
    log_write_all(text, (unsigned long)strlen(text));
}

static void log_value(const char *prefix, long value) {
    char buf[128];
    int n = oa_snprintf(buf, sizeof(buf), "%s%ld\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static void log_hex(const char *prefix, unsigned int value) {
    char buf[128];
    int n = oa_snprintf(buf, sizeof(buf), "%s%x\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static Layer *find_in_tabs(const char *id) {
    Layer *layer = oa_yui_find_layer("tabs");
    if (!layer || !layer->component) {
        return NULL;
    }
    TabComponent *tabs = (TabComponent *)layer->component;
    for (int i = 0; i < tabs->tab_count; i++) {
        Layer *content = tabs->tabs[i].content_layer;
        if (content) {
            Layer *found = find_layer_by_id(content, id);
            if (found) {
                return found;
            }
        }
    }
    return NULL;
}

static Layer *find_ui(const char *id) {
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        return layer;
    }
    return find_in_tabs(id);
}

static int file_available(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static void wait_for_assets(void) {
    for (int i = 0; i < 500; i++) {
        if (file_available("/apps/yui-desktop/ui.json")) {
            return;
        }
        oa_sleep_ms(20);
    }
}

static void on_click(const char *id, void *user) {
    (void)user;
    if (!id) {
        return;
    }
    if (strcmp(id, "run_btn") == 0) {
        g_clicks++;
        Layer *status = oa_yui_find_layer("status_label");
        if (status) {
            layer_set_text(status, "RUN TEST OK");
            mark_layer_dirty(status, DIRTY_TEXT);
        }
    } else if (strcmp(id, "dlg_btn") == 0) {
        Layer *layer = oa_yui_find_layer("info_dialog");
        if (layer && layer->component) {
            dialog_component_show((DialogComponent *)layer->component, 180, 150);
        }
    }
}

int main(void) {
    log_line("[yui-desktop] start\n");
    wait_for_assets();

    int rc = oa_yui_load_theme("/apps/yui-desktop/mocha.json");
    log_value("[yui-desktop] theme load rc=", rc);
    if (rc == 0) {
        rc = oa_yui_set_theme("mocha");
        log_value("[yui-desktop] theme set rc=", rc);
    }

    rc = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        rc = oa_yui_init_file_backend("/apps/yui-desktop/ui.json",
                                      OA_YUI_BACKEND_XCLIENT, UI_W, UI_H,
                                      NULL, 0, NULL, "YUI Desktop");
        if (rc == 0) {
            break;
        }
        oa_sleep_ms(20);
    }
    if (rc == 0) {
        log_line("[yui-desktop] backend xclient\n");
    } else {
        g_mem_fb = (uint32_t *)malloc((size_t)UI_W * (size_t)UI_H * 4U);
        if (!g_mem_fb) {
            log_line("[yui-desktop] memory framebuffer alloc failed\n");
            return 1;
        }
        rc = oa_yui_init_file_backend("/apps/yui-desktop/ui.json",
                                      OA_YUI_BACKEND_MEMORY, UI_W, UI_H,
                                      g_mem_fb,
                                      (unsigned long)UI_W * UI_H * 4UL, NULL,
                                      NULL);
        if (rc != 0) {
            log_value("[yui-desktop] init failed rc=", rc);
            free(g_mem_fb);
            return 1;
        }
        log_line("[yui-desktop] backend memory\n");
    }

    Layer *root = oa_yui_root();
    if (!root) {
        log_line("[yui-desktop] no root layer\n");
        return 1;
    }

    if (!root->font || !root->font->default_font ||
        !root->font->default_font->priv) {
        log_line("[yui-desktop] ttf font missing\n");
        return 1;
    }
    log_line("[yui-desktop] ttf font ok\n");
    log_value("[yui-desktop] measure=",
              (long)backend_measure_text_width(root->font->default_font,
                                               "YUI Desktop"));

    Layer *probe = oa_yui_find_layer("theme_probe");
    if (probe) {
        unsigned int color = ((unsigned int)probe->color.r << 16) |
                             ((unsigned int)probe->color.g << 8) |
                             (unsigned int)probe->color.b;
        log_hex("[yui-desktop] theme color=", color);
    }

    static const char *ids[] = {
        "yui_desktop",   /* View */
        "title",         /* Label */
        "run_btn",       /* Button */
        "header_progress", /* Progress */
        "name_input",    /* Input */
        "logo",          /* Image */
        "demo_list",     /* List */
        "demo_grid",     /* Grid */
        "chk_theme",     /* Checkbox */
        "radio_grid",    /* Radiobox */
        "editor",        /* Text */
        "demo_tree",     /* Treeview */
        "tabs",          /* Tab */
        "opacity_slider",/* Slider */
        "theme_select",  /* Select */
        "diagram_scroll",/* Scrollbar */
        "menu_demo",     /* Menu */
        "info_dialog",   /* Dialog */
        "clock",         /* Clock */
        "sash_demo",     /* Sash */
        "demo_table",    /* Table */
        "pager",         /* Pagination */
        "loading_spin",  /* Loading */
        "edgeAB",        /* Connector */
        "drag_panel",    /* Draggable */
        "terminal"       /* Terminal */
    };
    int found = 0;
    int total = (int)(sizeof(ids) / sizeof(ids[0]));
    for (int i = 0; i < total; i++) {
        if (find_ui(ids[i])) {
            found++;
        } else {
            log_line("[yui-desktop] missing ");
            log_line(ids[i]);
            log_line("\n");
        }
    }
    log_value("[yui-desktop] components=", found);
    if (found != total) {
        log_line("[yui-desktop] component check failed\n");
        return 1;
    }

    Layer *logo = find_ui("logo");
    if (!logo) {
        log_line("[yui-desktop] logo layer missing\n");
        return 1;
    }

    Layer *tabs_layer = find_ui("tabs");
    oa_yui_on_click("run_btn", on_click, NULL);
    oa_yui_on_click("dlg_btn", on_click, NULL);

    oa_yui_render();

    if (logo->texture) {
        int tw = 0;
        int th = 0;
        backend_query_texture(logo->texture, NULL, NULL, &tw, &th);
        log_value("[yui-desktop] logo tex w=", tw);
        log_value("[yui-desktop] logo tex h=", th);
        if (tw != 64 || th != 64) {
            log_line("[yui-desktop] logo texture size mismatch\n");
            return 1;
        }
    } else {
        log_line("[yui-desktop] logo texture missing\n");
        return 1;
    }

    /* Inline JSON styles override the built-in mocha theme for View/Label
     * too (upstream layer.c fix in port patch 0003). */
    unsigned long bg = oa_yui_count_color(0x11111bU);
    unsigned long panel = oa_yui_count_color(0x181825U);
    unsigned long accent = oa_yui_count_color(0x89b4faU);
    unsigned long logo_glyph = oa_yui_count_color(0xf7faffU);
    log_value("[yui-desktop] bg pixels=", (long)bg);
    log_value("[yui-desktop] panel pixels=", (long)panel);
    log_value("[yui-desktop] accent pixels=", (long)accent);
    log_value("[yui-desktop] logo glyph pixels=", (long)logo_glyph);
    if (bg < 5000 || panel < 40000 || accent < 100 || logo_glyph < 10) {
        log_line("[yui-desktop] pixels failed\n");
        return 1;
    }
    log_line("[yui-desktop] pixels ok\n");
    log_hex("[yui-desktop] checksum=", oa_yui_checksum());

    /* Button click -> callback + layer text update. */
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    Layer *run_btn = find_ui("run_btn");
    oa_yui_layer_rect("run_btn", &x, &y, &w, &h);
    int handled = oa_yui_tap(x + w / 2, y + h / 2);
    log_value("[yui-desktop] run tap handled=", handled);
    log_value("[yui-desktop] run clicks=", g_clicks);
    Layer *status = oa_yui_find_layer("status_label");
    if (g_clicks != 1 || !status || !status->text ||
        strcmp(status->text, "RUN TEST OK") != 0) {
        log_line("[yui-desktop] run button failed\n");
        return 1;
    }
    log_line("[yui-desktop] run button ok\n");

    /* Checkbox toggle. */
    Layer *chk_layer = find_ui("chk_theme");
    oa_yui_layer_rect("chk_theme", &x, &y, &w, &h);
    int before = checkbox_component_is_checked(
        (CheckboxComponent *)chk_layer->component);
    oa_yui_tap(x + w / 2, y + h / 2);
    int after = checkbox_component_is_checked(
        (CheckboxComponent *)chk_layer->component);
    log_value("[yui-desktop] checkbox before=", before);
    log_value("[yui-desktop] checkbox after=", after);
    if (before == after) {
        log_line("[yui-desktop] checkbox failed\n");
        return 1;
    }
    checkbox_component_set_checked((CheckboxComponent *)chk_layer->component,
                                   before);

    /* Radiobox group switch. */
    Layer *radio_grid = find_ui("radio_grid");
    Layer *radio_list = find_ui("radio_list");
    oa_yui_layer_rect("radio_list", &x, &y, &w, &h);
    oa_yui_tap(x + w / 2, y + h / 2);
    int grid_checked = radiobox_component_is_checked(
        (RadioboxComponent *)radio_grid->component);
    int list_checked = radiobox_component_is_checked(
        (RadioboxComponent *)radio_list->component);
    log_value("[yui-desktop] radiobox grid=", grid_checked);
    log_value("[yui-desktop] radiobox list=", list_checked);
    if (grid_checked || !list_checked) {
        log_line("[yui-desktop] radiobox failed\n");
        return 1;
    }
    radiobox_component_set_checked((RadioboxComponent *)radio_grid->component,
                                   1);

    /* Slider value change. */
    Layer *slider_layer = find_ui("opacity_slider");
    oa_yui_layer_rect("opacity_slider", &x, &y, &w, &h);
    oa_yui_tap(x + (w * 3) / 4, y + h / 2);
    float slider_val = slider_component_get_value(
        (SliderComponent *)slider_layer->component);
    log_value("[yui-desktop] slider value=", (long)slider_val);
    if (slider_val < 40.0f || slider_val > 95.0f) {
        log_line("[yui-desktop] slider failed\n");
        return 1;
    }
    slider_component_set_value((SliderComponent *)slider_layer->component,
                               64.0f);

    /* Input focus + text input event. */
    Layer *input_layer = find_ui("name_input");
    oa_yui_layer_rect("name_input", &x, &y, &w, &h);
    oa_yui_tap(x + w / 2, y + h / 2);
    oa_yui_text_input("OSA");
    log_line("[yui-desktop] input text=");
    if (input_layer->text) {
        log_line(input_layer->text);
    }
    log_line("\n");
    if (!input_layer->text || strcmp(input_layer->text, "OSA") != 0) {
        log_line("[yui-desktop] input failed\n");
        return 1;
    }

    /* List wheel scroll. */
    Layer *list_layer = find_ui("demo_list");
    oa_yui_layer_rect("demo_list", &x, &y, &w, &h);
    int scroll_before = list_layer->scroll_offset;
    oa_yui_wheel(x + w / 2, y + h / 2, -3);
    int scroll_after = list_layer->scroll_offset;
    log_value("[yui-desktop] list scroll before=", scroll_before);
    log_value("[yui-desktop] list scroll after=", scroll_after);
    if (scroll_after == scroll_before) {
        log_line("[yui-desktop] list wheel failed\n");
        return 1;
    }
    /* Scroll back to the top for clean screenshots. */
    oa_yui_wheel(x + w / 2, y + h / 2, 3);
    log_value("[yui-desktop] list scroll restored=", list_layer->scroll_offset);

    /* Clear transient hover/focus so screenshots show normal widget states. */
    focus_clear();
    oa_yui_pointer_move(2, 2);

    /* Tab switching: render every tab page and capture screenshots. */
    if (tabs_layer && tabs_layer->component) {
        static const char *tab_shots[] = {
            "/ext2/yui-desktop-editor.png",
            "/ext2/yui-desktop-table.png",
            "/ext2/yui-desktop-terminal.png",
            "/ext2/yui-desktop-diagram.png"
        };
        TabComponent *tabs = (TabComponent *)tabs_layer->component;
        for (int i = 0; i < tabs->tab_count; i++) {
            tab_component_set_active_tab(tabs, i);
            oa_yui_render();
            if (i == 2) {
                Layer *term_layer = find_ui("terminal");
                if (term_layer && term_layer->component) {
                    TerminalComponent *term =
                        (TerminalComponent *)term_layer->component;
                    terminal_component_append_output(
                        term, "YUI desktop terminal online");
                    log_line("[yui-desktop] terminal output ok\n");
                    oa_yui_render();
                }
            }
            log_value("[yui-desktop] tab checksum ", i);
            log_hex("", oa_yui_checksum());
            if (i < 4) {
                rc = oa_yui_screenshot_png(tab_shots[i]);
                log_value("[yui-desktop] tab screenshot rc=", rc);
                if (rc != 0) {
                    log_line("[yui-desktop] tab screenshot failed\n");
                    return 1;
                }
            }
        }
        tab_component_set_active_tab(tabs, 0);
        oa_yui_render();
    }

    /* Dialog popup open/render/close. */
    Layer *dlg_btn = find_ui("dlg_btn");
    oa_yui_layer_rect("dlg_btn", &x, &y, &w, &h);
    oa_yui_tap(x + w / 2, y + h / 2);
    Layer *dialog_layer = oa_yui_find_layer("info_dialog");
    DialogComponent *dialog = dialog_layer && dialog_layer->component
                                  ? (DialogComponent *)dialog_layer->component
                                  : NULL;
    int opened = dialog ? dialog_component_is_opened(dialog) : 0;
    log_value("[yui-desktop] dialog opened=", opened);
    if (!opened) {
        log_line("[yui-desktop] dialog failed\n");
        return 1;
    }
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    log_hex("[yui-desktop] dialog checksum=", oa_yui_checksum());
    rc = oa_yui_screenshot_png("/ext2/yui-desktop-dialog.png");
    log_value("[yui-desktop] dialog screenshot rc=", rc);
    dialog_component_hide(dialog);
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    log_hex("[yui-desktop] final checksum=", oa_yui_checksum());

    rc = oa_yui_screenshot_png("/ext2/yui-desktop.png");
    log_value("[yui-desktop] screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-desktop] screenshot failed\n");
        return 1;
    }
    log_line("[yui-desktop] screenshot /ext2/yui-desktop.png\n");

    /* Drive a couple of live xclient frames (event pump + present). */
    for (int i = 0; i < 3; i++) {
        oa_yui_tick();
        oa_sleep_ms(20);
    }

    oa_yui_shutdown();
    log_line("[yui-desktop] done\n");
    return 0;
}
