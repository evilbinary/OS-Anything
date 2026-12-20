/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * XWin client library ABI (EL0 user library).
 *
 * The client creates a shared-memory window surface, keeps it mapped locally
 * and asks xserver to composite/present it.  Mouse and keyboard events arrive
 * through xserver IPC; no kernel syscalls specific to windows are used.
 */

#ifndef OA_XCLIENT_H
#define OA_XCLIENT_H

#define XCLIENT_MAX_CLIENT_WINDOWS 2
#define XCLIENT_MAX_WINDOW_BYTES (256UL * 1024UL)
#define XCLIENT_WINDOW_SHM_VA 0x48780000UL
#define XCLIENT_WINDOW_SHM_STRIDE 0x40000UL

/* IPC opcodes (kept in a shared header so xserver and xclient agree). */
#define XCLIENT_OP_CREATE 1
#define XCLIENT_OP_DESTROY 2
#define XCLIENT_OP_PRESENT 3
#define XCLIENT_OP_MOVE 4
#define XCLIENT_OP_SHOW 5
#define XCLIENT_OP_TITLE 6
#define XCLIENT_OP_GET_EVENT 7

/* Event types. */
#define XCLIENT_EVENT_NONE 0U
#define XCLIENT_EVENT_MOUSE_MOVE 1U
#define XCLIENT_EVENT_MOUSE_DOWN 2U
#define XCLIENT_EVENT_MOUSE_UP 3U
#define XCLIENT_EVENT_MOUSE_WHEEL 4U
#define XCLIENT_EVENT_KEY_DOWN 5U
#define XCLIENT_EVENT_KEY_UP 6U
#define XCLIENT_EVENT_FOCUS_IN 7U
#define XCLIENT_EVENT_FOCUS_OUT 8U
#define XCLIENT_EVENT_CLOSE 9U

#define XCLIENT_BUTTON_LEFT 1U
#define XCLIENT_BUTTON_RIGHT 2U
#define XCLIENT_BUTTON_MIDDLE 4U

typedef unsigned int xclient_window_t;

typedef struct xclient_event {
    unsigned int type;
    unsigned int window_id;
    int x;
    int y;
    unsigned int button;
    int wheel;
    unsigned int keycode;
    unsigned int pressed;
    unsigned int mods;
    unsigned int ch;
} xclient_event_t;

int xclient_connect(void);
void xclient_disconnect(void);
int xclient_connected(void);

xclient_window_t xclient_window_create(int x, int y, unsigned int width,
                                       unsigned int height, const char *title);
int xclient_window_destroy(xclient_window_t win);
void *xclient_window_framebuffer(xclient_window_t win);
unsigned int xclient_window_width(xclient_window_t win);
unsigned int xclient_window_height(xclient_window_t win);
int xclient_window_present(xclient_window_t win);
int xclient_window_move(xclient_window_t win, int x, int y);
int xclient_window_show(xclient_window_t win, int show);
int xclient_window_set_title(xclient_window_t win, const char *title);

/* Returns 1 when an event was returned, 0 when the queue is empty, <0 on
 * invalid window/IPC error. */
int xclient_poll_event(xclient_window_t win, xclient_event_t *event);

#endif /* OA_XCLIENT_H */
