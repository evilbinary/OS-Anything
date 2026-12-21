/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * xserver client library: window shared-memory surface + IPC operations.
 */

#include "xclient.h"

#include "mk.h"

typedef struct {
    int used;
    xclient_window_t id;
    long shm_id;
    unsigned long shm_va;
    unsigned long shm_size;
    unsigned char *fb;
    unsigned int width;
    unsigned int height;
    unsigned int buf_w;
    unsigned int buf_h;
    unsigned int stride;
    unsigned int buffer_scale_x1000;
} xclient_local_window_t;

static xclient_local_window_t g_windows[XCLIENT_MAX_CLIENT_WINDOWS];
static int g_endpoint_ready;

static unsigned int scale_dim(unsigned int logical, unsigned int scale_x1000) {
    return (unsigned int)(((unsigned long long)logical *
                           (unsigned long long)scale_x1000 + 999ULL) /
                          1000ULL);
}

static int buffer_fits(unsigned int width, unsigned int height,
                       unsigned int scale_x1000) {
    if (width == 0 || height == 0 || scale_x1000 < 500U ||
        scale_x1000 > XCLIENT_MAX_BUFFER_SCALE) {
        return 0;
    }
    unsigned long long bw = scale_dim(width, scale_x1000);
    unsigned long long bh = scale_dim(height, scale_x1000);
    unsigned long long bytes = bw * bh * 4ULL;
    return bytes > 0 && bytes <= (unsigned long long)XCLIENT_MAX_WINDOW_BYTES;
}

static void window_set_logical_size(xclient_local_window_t *w,
                                    unsigned int width, unsigned int height) {
    w->width = width;
    w->height = height;
    w->buf_w = scale_dim(width, w->buffer_scale_x1000);
    w->buf_h = scale_dim(height, w->buffer_scale_x1000);
    w->stride = w->buf_w * 4U;
}

static const char *pack_title(const char *title, unsigned long *w0,
                              unsigned long *w1) {
    char tmp[8];
    for (int i = 0; i < 8; i++) {
        tmp[i] = (title && title[i]) ? title[i] : 0;
        if (!title || !title[i]) {
            for (int j = i + 1; j < 8; j++) {
                tmp[j] = 0;
            }
            break;
        }
    }
    *w0 = 0;
    *w1 = 0;
    for (int i = 0; i < 4; i++) {
        *w0 |= ((unsigned long)(unsigned char)tmp[i]) << (8 * i);
        *w1 |= ((unsigned long)(unsigned char)tmp[i + 4]) << (8 * i);
    }
    return title;
}

static int ensure_endpoint(void) {
    if (g_endpoint_ready) {
        return 0;
    }
    long token = mk_cap_token(MK_CAP_OBJ_ENDPOINT, MK_EP_XSERVER);
    if (token <= 0) {
        return -2;
    }
    mk_ipc_bind_cap(MK_EP_XSERVER, (unsigned int)token);
    g_endpoint_ready = 1;
    return 0;
}

int xclient_connect(void) {
    return ensure_endpoint();
}

void xclient_disconnect(void) {
    for (int i = 0; i < XCLIENT_MAX_CLIENT_WINDOWS; i++) {
        if (g_windows[i].used) {
            (void)xclient_window_destroy(g_windows[i].id);
        }
    }
    g_endpoint_ready = 0;
}

int xclient_connected(void) {
    return g_endpoint_ready;
}

static xclient_local_window_t *find_window(xclient_window_t win) {
    for (int i = 0; i < XCLIENT_MAX_CLIENT_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].id == win) {
            return &g_windows[i];
        }
    }
    return 0;
}

static long xclient_call(mk_msg_t *msg) {
    if (!msg) {
        return -22;
    }
    if (ensure_endpoint() != 0) {
        return -2;
    }
    long rc = -11;
    for (int i = 0; i < 1000; i++) {
        rc = mk_ipc_call(MK_EP_XSERVER, msg);
        if (rc != -11 && rc != -32) {
            return rc;
        }
        mk_sleep_ticks(2);
    }
    return rc;
}

int xclient_display_info(xclient_display_info_t *out) {
    if (!out) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_DISPLAY_INFO;
    long rc = xclient_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    memset(out, 0, sizeof(*out));
    out->logical_w = (unsigned int)msg.words[0];
    out->logical_h = (unsigned int)msg.words[1];
    out->phys_w = (unsigned int)msg.words[2];
    out->phys_h = (unsigned int)msg.words[3];
    out->scale_x1000 = (unsigned int)msg.words[4];
    if (out->scale_x1000 == 0) {
        out->scale_x1000 = XCLIENT_SCALE_ONE;
    }
    return 0;
}

xclient_window_t xclient_window_create_hidpi(int x, int y, unsigned int width,
                                             unsigned int height,
                                             unsigned int buffer_scale_x1000,
                                             const char *title) {
    if (buffer_scale_x1000 == 0) {
        buffer_scale_x1000 = XCLIENT_SCALE_ONE;
    }
    if (!buffer_fits(width, height, buffer_scale_x1000)) {
        return 0;
    }
    /* The window surface always reserves the maximum surface; resize/maximize
     * only changes the logical width/height and derived buffer stride. */
    unsigned long map_size = XCLIENT_MAX_WINDOW_BYTES;
    if (ensure_endpoint() != 0) {
        return 0;
    }
    int slot = -1;
    for (int i = 0; i < XCLIENT_MAX_CLIENT_WINDOWS; i++) {
        if (!g_windows[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return 0;
    }
    long shm_id = mk_shm_create(map_size, MK_SHM_READ | MK_SHM_WRITE);
    if (shm_id <= 0) {
        return 0;
    }
    unsigned long va = XCLIENT_WINDOW_SHM_VA +
                       (unsigned long)slot * XCLIENT_WINDOW_SHM_STRIDE;
    if (mk_shm_map(shm_id, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        (void)mk_shm_destroy(shm_id);
        return 0;
    }
    unsigned char *fb = (unsigned char *)va;
    long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)shm_id);
    if (token <= 0) {
        (void)mk_shm_unmap(shm_id, va);
        (void)mk_shm_destroy(shm_id);
        return 0;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_CREATE;
    msg.words[0] = (unsigned long)(long)x;
    msg.words[1] = (unsigned long)(long)y;
    msg.words[2] = width;
    msg.words[3] = height;
    unsigned long tw0 = 0, tw1 = 0;
    pack_title(title, &tw0, &tw1);
    msg.words[4] = tw0;
    msg.words[5] = tw1;
    msg.words[6] = buffer_scale_x1000;
    msg.cap = (unsigned int)token;
    long rc = xclient_call(&msg);
    if (rc < 0 || msg.code < 0 || msg.words[0] == 0) {
        (void)mk_shm_unmap(shm_id, va);
        (void)mk_shm_destroy(shm_id);
        return 0;
    }
    xclient_local_window_t *w = &g_windows[slot];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->id = (xclient_window_t)msg.words[0];
    w->shm_id = shm_id;
    w->shm_va = va;
    w->shm_size = map_size;
    w->fb = fb;
    w->buffer_scale_x1000 = buffer_scale_x1000;
    window_set_logical_size(w, width, height);
    return w->id;
}

xclient_window_t xclient_window_create(int x, int y, unsigned int width,
                                       unsigned int height, const char *title) {
    return xclient_window_create_hidpi(x, y, width, height, XCLIENT_SCALE_ONE,
                                       title);
}

int xclient_window_destroy(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    if (!w) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_DESTROY;
    msg.words[0] = win;
    long rc = xclient_call(&msg);
    (void)mk_shm_unmap(w->shm_id, w->shm_va);
    (void)mk_shm_destroy(w->shm_id);
    int slot = (int)(w - g_windows);
    memset(w, 0, sizeof(*w));
    if (rc < 0) {
        return (int)rc;
    }
    if (slot < 0) {
        return -22;
    }
    return 0;
}

void *xclient_window_framebuffer(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? (void *)w->fb : 0;
}

unsigned int xclient_window_width(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->width : 0;
}

unsigned int xclient_window_height(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->height : 0;
}

unsigned int xclient_window_buffer_width(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->buf_w : 0;
}

unsigned int xclient_window_buffer_height(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->buf_h : 0;
}

unsigned int xclient_window_stride(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->stride : 0;
}

unsigned int xclient_window_buffer_scale(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    return w ? w->buffer_scale_x1000 : 0;
}

int xclient_window_present(xclient_window_t win) {
    xclient_local_window_t *w = find_window(win);
    if (!w) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_PRESENT;
    msg.words[0] = win;
    /* Logical geometry plus the physical buffer shape currently rendered in
     * the shared surface; xserver scales the previous buffer until redraw. */
    msg.words[1] = w->width;
    msg.words[2] = w->height;
    msg.words[3] = w->buf_w;
    msg.words[4] = w->buf_h;
    msg.words[5] = w->stride;
    msg.words[6] = w->buffer_scale_x1000;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_window_move(xclient_window_t win, int x, int y) {
    if (!find_window(win)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_MOVE;
    msg.words[0] = win;
    msg.words[1] = (unsigned long)(long)x;
    msg.words[2] = (unsigned long)(long)y;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_window_show(xclient_window_t win, int show) {
    if (!find_window(win)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_SHOW;
    msg.words[0] = win;
    msg.words[1] = show ? 1UL : 0UL;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_window_set_title(xclient_window_t win, const char *title) {
    if (!find_window(win)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_TITLE;
    msg.words[0] = win;
    unsigned long tw0 = 0, tw1 = 0;
    pack_title(title, &tw0, &tw1);
    msg.words[4] = tw0;
    msg.words[5] = tw1;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

static int xclient_window_op(xclient_window_t win, unsigned long op) {
    if (!find_window(win)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = op;
    msg.words[0] = win;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_window_resize(xclient_window_t win, unsigned int width,
                          unsigned int height) {
    xclient_local_window_t *w = find_window(win);
    if (!w || !buffer_fits(width, height, w->buffer_scale_x1000)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_RESIZE;
    msg.words[0] = win;
    msg.words[1] = width;
    msg.words[2] = height;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_window_minimize(xclient_window_t win) {
    return xclient_window_op(win, XCLIENT_OP_MINIMIZE);
}

int xclient_window_maximize(xclient_window_t win) {
    return xclient_window_op(win, XCLIENT_OP_MAXIMIZE);
}

int xclient_window_restore(xclient_window_t win) {
    return xclient_window_op(win, XCLIENT_OP_RESTORE);
}

int xclient_window_set_fullscreen(xclient_window_t win, int fullscreen) {
    if (!find_window(win)) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_FULLSCREEN;
    msg.words[0] = win;
    msg.words[1] = fullscreen ? 1UL : 0UL;
    long rc = xclient_call(&msg);
    return rc < 0 ? (int)rc : (int)msg.code;
}

int xclient_poll_event(xclient_window_t win, xclient_event_t *event) {
    xclient_local_window_t *lw = find_window(win);
    if (!event || !lw) {
        return -22;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = XCLIENT_OP_GET_EVENT;
    msg.words[0] = win;
    long rc = xclient_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code == 0) {
        return 0;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    memset(event, 0, sizeof(*event));
    event->type = (unsigned int)msg.words[0];
    event->window_id = (unsigned int)msg.words[5];
    if (event->type == XCLIENT_EVENT_MOUSE_MOVE ||
        event->type == XCLIENT_EVENT_MOUSE_DOWN ||
        event->type == XCLIENT_EVENT_MOUSE_UP ||
        event->type == XCLIENT_EVENT_MOUSE_WHEEL) {
        event->x = (int)(long)msg.words[1];
        event->y = (int)(long)msg.words[2];
        event->button = (unsigned int)msg.words[3];
        event->wheel = (int)(long)msg.words[4];
    } else if (event->type == XCLIENT_EVENT_RESIZE ||
               event->type == XCLIENT_EVENT_MAXIMIZE ||
               event->type == XCLIENT_EVENT_RESTORE ||
               event->type == XCLIENT_EVENT_MINIMIZE) {
        event->width = (unsigned int)msg.words[1];
        event->height = (unsigned int)msg.words[2];
        event->old_width = (unsigned int)msg.words[3];
        event->old_height = (unsigned int)msg.words[4];
        if ((event->type == XCLIENT_EVENT_RESIZE ||
             event->type == XCLIENT_EVENT_MAXIMIZE ||
             event->type == XCLIENT_EVENT_RESTORE) &&
            buffer_fits(event->width, event->height,
                        lw->buffer_scale_x1000)) {
            window_set_logical_size(lw, event->width, event->height);
        }
    } else {
        event->keycode = (unsigned int)msg.words[1];
        event->pressed = (unsigned int)msg.words[2];
        event->mods = (unsigned int)msg.words[3];
        event->ch = (unsigned int)msg.words[4];
    }
    event->scale = lw->buffer_scale_x1000;
    return 1;
}
