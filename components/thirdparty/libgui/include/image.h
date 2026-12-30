/*
 * OS-Anything libgui compatibility shim: bitmap API used by libetk.
 */
#ifndef OSA_LIBGUI_IMAGE_H
#define OSA_LIBGUI_IMAGE_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bitmap {
    i32 w;
    i32 h;
    i32 length;
    i32 bitperpixel;
    void *bits;
    i32 alpha_flag;
} bitmap_t;

void *bitmap_create(i32 w, i32 h, u32 bitperpixel, u32 color);

#ifdef __cplusplus
}
#endif

#endif
