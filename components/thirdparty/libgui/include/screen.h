/*
 * OS-Anything libgui compatibility shim: screen API used by SDL yiyiya.
 */
#ifndef SCREEN_H
#define SCREEN_H

#include "gui_types.h"
#include "event.h"
#include "image.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCREEN_MODE_FB = 0,
    SCREEN_MODE_XWIN = 1,
    SCREEN_MODE_XWIN_BUFFER = 2,
    SCREEN_MODE_WAYLAND = 3,
    SCREEN_MODE_XWIN_WINDOW = 4,
    SCREEN_MODE_XWIN_WINDOW_BUFFER = 5
} screen_mode_t;

typedef struct screen_point_t {
    i32 x;
    i32 y;
} screen_point_t;

typedef struct framebuffer_info {
    u32 width;
    u32 height;
    u32 bpp;
    u32 mode;
    u32 *frambuffer;
    u32 framebuffer_count;
    u32 framebuffer_index;
    u32 framebuffer_length;
    u32 inited;
    u32 *write;
    u32 *flip_buffer;
    u32 format;
} framebuffer_info_t;

typedef struct screen_info {
    int width;
    int height;
    int bpp;
    u32 *buffer;
    u32 *pbuffer;
    u32 buffer_length;
    screen_point_t cur;
    u8 *ASC;
    int fd;
    framebuffer_info_t fb;
    screen_mode_t screen_mode;
    u32 xwin_handle;
    i32 content_x;
    i32 content_y;
    u32 canvas_fmt;
} screen_info_t;

#define FB_FMT_UNKNOWN 0
#define FB_FMT_RGB555 1
#define FB_FMT_RGB565 2
#define FB_FMT_BGR565 3
#define FB_FMT_ARGB8888 4
#define FB_FMT_RGB888 5
#define FB_FMT_NV12 6

void screen_init(void);
void screen_init_buffer(void);
screen_info_t *screen_info(void);
void screen_flush(void);
void screen_set_title(const char *title);
void screen_fill_rect(i32 x, i32 y, i32 w, i32 h, u32 color);
void screen_show_bitmap(i32 x, i32 y, i32 width, i32 height, bitmap_t *bitmap);
void screen_set_size(u32 width, u32 height);
screen_mode_t screen_get_mode(void);
void screen_init_with_mode(screen_mode_t mode);

#ifdef __cplusplus
}
#endif

#endif
