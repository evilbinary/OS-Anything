/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include "etk.h"
#include "etk_button.h"
#include "etk_canvas.h"
#include "etk_color.h"
#include "etk_global.h"

int main(void) {
    oa_puts("[etk-test] start\n");
    char line[128];

    if (etk_init(0, NULL) != RET_OK) {
        oa_puts("[etk-test] init failed\n");
        return 1;
    }

    EtkColor bg;
    etk_color_init(&bg, WHITE, etkglobal.display->format);
    EtkCanvas *canvas = etk_canvas_create(16, 16, bg);
    int canvas_ok = canvas != NULL && canvas->bitmap != NULL &&
                    canvas->bitmap->bits != NULL &&
                    canvas->bitmap->bitperpixel == 32;
    if (canvas_ok) {
        etk_canvas_fill_rect(canvas, 2, 2, 4, 4, GREEN);
        u32 *pixels = (u32 *)canvas->bitmap->bits;
        canvas_ok = pixels[3 * canvas->bitmap->w + 3] == GREEN &&
                    pixels[0] != GREEN;
    }
    oa_snprintf(line, sizeof(line), "[etk-test] canvas %dx%d %s\n",
                canvas ? canvas->bitmap ? canvas->bitmap->w : 0 : 0,
                canvas ? canvas->bitmap ? canvas->bitmap->h : 0 : 0,
                canvas_ok ? "ok" : "fail");
    oa_puts(line);

    EtkWidget *button = etk_button_create(0, 0, 80, 24);
    etk_widget_set_text(button, "OK");
    int widget_ok = button != NULL && button->canvas != NULL &&
                    button->canvas->bitmap != NULL &&
                    etk_button_on_paint(button) == RET_OK;
    oa_snprintf(line, sizeof(line), "[etk-test] widget button %s\n",
                widget_ok ? "ok" : "fail");
    oa_puts(line);

    int all = canvas_ok && widget_ok;
    oa_puts(all ? "[etk-test] ok\n" : "[etk-test] fail\n");
    return all ? 0 : 1;
}
