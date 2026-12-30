/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 smoke test for the YiYiYa-eggs graphics/parser third-party libraries
 * built by ymake: FreeType and Cairo.
 */

#include "libuser.h"

#include <cairo.h>
#include <ft2build.h>
#include <stdint.h>
#include <string.h>

#include FT_FREETYPE_H

static void report_step(const char *name, int ok) {
    char line[128];
    oa_snprintf(line, sizeof(line), "[thirdparty-gfx-test] %s %s\n", name,
                ok ? "ok" : "fail");
    oa_puts(line);
}

static int test_freetype(void) {
    FT_Library library = NULL;
    if (FT_Init_FreeType(&library) != 0 || !library) {
        return 0;
    }
    FT_Int major = 0;
    FT_Int minor = 0;
    FT_Int patch = 0;
    FT_Library_Version(library, &major, &minor, &patch);
    int ok = major == 2 && minor == 14 && patch == 3;
    FT_Done_FreeType(library);
    return ok;
}

static int test_cairo(void) {
    cairo_surface_t *surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, 4);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return 0;
    }
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1.0, 0.0, 0.0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    const unsigned char *data = cairo_image_surface_get_data(surface);
    int ok = cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS && data &&
             data[0] == 0 && data[1] == 0 && data[2] == 255 && data[3] == 255;
    cairo_surface_destroy(surface);
    return ok;
}

int main(void) {
    oa_puts("[thirdparty-gfx-test] start\n");
    int freetype_ok = test_freetype();
    int cairo_ok = test_cairo();
    report_step("freetype", freetype_ok);
    report_step("cairo", cairo_ok);
    oa_puts("[thirdparty-gfx-test] ok\n");
    return freetype_ok && cairo_ok ? 0 : 1;
}
