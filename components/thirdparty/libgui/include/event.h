/*
 * OS-Anything libgui compatibility shim: event API used by SDL yiyiya.
 */
#ifndef EVENT_H
#define EVENT_H

#include "gui_types.h"

enum {
    KEY_PRESS_DOWN = 1,
    KEY_PRESS_UP,
    MOUSE_MOTION,
    MOUSE_BUTTON_DOWN,
    MOUSE_BUTTON_UP,
};

#define BUTTON_MASK 0x7
#define BUTTON_LEFT 1
#define BUTTON_RIGHT 2
#define BUTTON_MIDDLE 4

typedef struct mouse_data {
    u32 sate;
    i32 x;
    i32 y;
} mouse_data_t;

typedef struct event {
    u32 type;
    u32 key;
    mouse_data_t mouse;
} event_t;

typedef struct event_info {
    mouse_data_t mouse;
    int mouse_fd;
    int is_init;
    int input_fd;
    int joystick_fd;
    int xwin_mode;
    u32 scan_code;
    u32 joystick_code;
    u32 key_map_type;
} event_info_t;

int event_init(void);
int event_poll(event_t *event);
int event_read_mouse(mouse_data_t *mouse_data);
int event_read_key(u32 *key);
int event_read_joystick(u32 *key);

#endif
