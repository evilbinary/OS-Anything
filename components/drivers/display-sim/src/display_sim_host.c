/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * Host-side display-sim presenter.  The engine maps the shared framebuffer
 * at DISPLAY_SIM_FB_BASE and starts a local window once an application draws
 * into it.  Windows uses Win32 GDI directly; Linux loads Xlib lazily via
 * dlopen and falls back to headless operation when no X display is available;
 * macOS uses the Cocoa presenter in display_sim_host_macos.m on the process
 * main thread.
 */

#include "display_sim_abi.h"

#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#endif

static void *g_host_fb;

int display_sim_host_fb_active(void) {
    volatile const unsigned int *fb =
        (volatile const unsigned int *)(uintptr_t)DISPLAY_SIM_FB_BASE;
    for (unsigned int i = 0; i < DISPLAY_SIM_MAX_WIDTH * DISPLAY_SIM_MAX_HEIGHT;
         i++) {
        if (fb[i] != 0U) {
            return 1;
        }
    }
    return 0;
}

#ifdef _WIN32

static LRESULT CALLBACK display_sim_wndproc(HWND hwnd, UINT msg,
                                            WPARAM wparam, LPARAM lparam) {
    (void)wparam;
    (void)lparam;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (dc && g_host_fb) {
            BITMAPINFO bmi;
            unsigned char *raw = (unsigned char *)&bmi;
            for (unsigned int i = 0; i < sizeof(bmi); i++) {
                raw[i] = 0;
            }
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = (LONG)DISPLAY_SIM_MAX_WIDTH;
            bmi.bmiHeader.biHeight = -(LONG)DISPLAY_SIM_MAX_HEIGHT;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            StretchDIBits(dc, 0, 0, (int)DISPLAY_SIM_MAX_WIDTH,
                          (int)DISPLAY_SIM_MAX_HEIGHT, 0, 0,
                          (int)DISPLAY_SIM_MAX_WIDTH,
                          (int)DISPLAY_SIM_MAX_HEIGHT, g_host_fb, &bmi,
                          DIB_RGB_COLORS, SRCCOPY);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_CLOSE) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wparam, lparam);
}

static DWORD WINAPI display_sim_window_thread(LPVOID arg) {
    (void)arg;
    while (!display_sim_fb_active()) {
        Sleep(16);
    }
    WNDCLASSA wc;
    unsigned char *raw = (unsigned char *)&wc;
    for (unsigned int i = 0; i < sizeof(wc); i++) {
        raw[i] = 0;
    }
    wc.lpfnWndProc = display_sim_wndproc;
    wc.hInstance = GetModuleHandleA(0);
    wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "OSAnythingDisplaySim";
    if (!RegisterClassA(&wc)) {
        return 0;
    }
    RECT rect;
    rect.left = 0;
    rect.top = 0;
    rect.right = (LONG)DISPLAY_SIM_MAX_WIDTH;
    rect.bottom = (LONG)DISPLAY_SIM_MAX_HEIGHT;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&rect, style, FALSE);
    HWND hwnd = CreateWindowExA(
        0, wc.lpszClassName, "OS-Anything display-sim", style,
        CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
        rect.bottom - rect.top, 0, 0, wc.hInstance, 0);
    if (!hwnd) {
        return 0;
    }
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    for (;;) {
        MSG msg;
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                return 0;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        InvalidateRect(hwnd, 0, FALSE);
        Sleep(16);
    }
}

__attribute__((constructor)) static void display_sim_host_init(void) {
    void *mem = VirtualAlloc((void *)(uintptr_t)DISPLAY_SIM_FB_BASE,
                             DISPLAY_SIM_MAP_SIZE,
                             MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem || (uintptr_t)mem != (uintptr_t)DISPLAY_SIM_FB_BASE) {
        return;
    }
    g_host_fb = mem;
    HANDLE thread = CreateThread(0, 0, display_sim_window_thread, 0, 0, 0);
    if (thread) {
        CloseHandle(thread);
    }
}

#else /* !_WIN32 */

typedef struct {
    void *lib;
    void *(*open_display)(const char *);
    int (*close_display)(void *);
    int (*default_screen)(void *);
    unsigned long (*root_window)(void *, int);
    void *(*default_visual)(void *, int);
    int (*default_depth)(void *, int);
    unsigned long (*create_simple_window)(void *, unsigned long, int, int,
                                          unsigned int, unsigned int,
                                          unsigned int, unsigned long,
                                          unsigned long);
    void (*select_input)(void *, unsigned long, long);
    void (*map_window)(void *, unsigned long);
    void (*store_name)(void *, unsigned long, const char *);
    void *(*create_gc)(void *, unsigned long, unsigned long, void *);
    void *(*create_image)(void *, void *, unsigned int, int, int, char *,
                          unsigned int, unsigned int, int, int);
    int (*put_image)(void *, unsigned long, void *, void *, int, int, int, int,
                     unsigned int, unsigned int);
    int (*pending)(void *);
    int (*next_event)(void *, void *);
    int (*flush_display)(void *);
    int (*free_gc)(void *, void *);
} x11_api_t;

static int display_sim_load_fn(void *lib, const char *name, void *out,
                               unsigned long size) {
    void *fn = dlsym(lib, name);
    if (!fn || !out || size != sizeof(fn)) {
        return -1;
    }
    unsigned char *dst = (unsigned char *)out;
    const unsigned char *src = (const unsigned char *)&fn;
    for (unsigned long i = 0; i < size; i++) {
        dst[i] = src[i];
    }
    return 0;
}

static int display_sim_x11_load(x11_api_t *api) {
    unsigned char *raw = (unsigned char *)api;
    for (unsigned int i = 0; i < sizeof(*api); i++) {
        raw[i] = 0;
    }
    api->lib = dlopen("libX11.so.6", RTLD_LAZY);
    if (!api->lib) {
        api->lib = dlopen("libX11.so", RTLD_LAZY);
    }
    if (!api->lib) {
        return -1;
    }
#define LOAD_X11(field, symbol)                                                \
    if (display_sim_load_fn(api->lib, symbol, &api->field,                     \
                            sizeof(api->field)) != 0) {                        \
        return -1;                                                             \
    }
    LOAD_X11(open_display, "XOpenDisplay")
    LOAD_X11(close_display, "XCloseDisplay")
    LOAD_X11(default_screen, "XDefaultScreen")
    LOAD_X11(root_window, "XRootWindow")
    LOAD_X11(default_visual, "XDefaultVisual")
    LOAD_X11(default_depth, "XDefaultDepth")
    LOAD_X11(create_simple_window, "XCreateSimpleWindow")
    LOAD_X11(select_input, "XSelectInput")
    LOAD_X11(map_window, "XMapWindow")
    LOAD_X11(store_name, "XStoreName")
    LOAD_X11(create_gc, "XCreateGC")
    LOAD_X11(create_image, "XCreateImage")
    LOAD_X11(put_image, "XPutImage")
    LOAD_X11(pending, "XPending")
    LOAD_X11(next_event, "XNextEvent")
    LOAD_X11(flush_display, "XFlush")
    LOAD_X11(free_gc, "XFreeGC")
#undef LOAD_X11
    return 0;
}

static void *display_sim_x11_thread(void *arg) {
    (void)arg;
    while (!display_sim_host_fb_active()) {
        usleep(16000);
    }
    x11_api_t api;
    if (display_sim_x11_load(&api) != 0) {
        return 0;
    }
    void *dpy = api.open_display(0);
    if (!dpy) {
        return 0;
    }
    int screen = api.default_screen(dpy);
    int depth = api.default_depth(dpy, screen);
    if (depth != 24 && depth != 32) {
        return 0;
    }
    unsigned long root = api.root_window(dpy, screen);
    void *visual = api.default_visual(dpy, screen);
    unsigned long win = api.create_simple_window(
        dpy, root, 0, 0, DISPLAY_SIM_MAX_WIDTH, DISPLAY_SIM_MAX_HEIGHT, 0,
        0, 0);
    if (!win) {
        return 0;
    }
    api.store_name(dpy, win, "OS-Anything display-sim");
    api.select_input(dpy, win, 1L << 15); /* ExposureMask */
    api.map_window(dpy, win);
    void *gc = api.create_gc(dpy, win, 0, 0);
    if (!gc) {
        return 0;
    }
    void *image = api.create_image(
        dpy, visual, (unsigned int)depth, 2, 0,
        (char *)(uintptr_t)DISPLAY_SIM_FB_BASE, DISPLAY_SIM_MAX_WIDTH,
        DISPLAY_SIM_MAX_HEIGHT, 32,
        (int)(DISPLAY_SIM_MAX_WIDTH * 4U));
    if (!image) {
        return 0;
    }
    unsigned char event_buf[256];
    for (;;) {
        while (api.pending(dpy) > 0) {
            api.next_event(dpy, event_buf);
        }
        api.put_image(dpy, win, gc, image, 0, 0, 0, 0,
                      DISPLAY_SIM_MAX_WIDTH, DISPLAY_SIM_MAX_HEIGHT);
        api.flush_display(dpy);
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 16000000L;
        nanosleep(&ts, 0);
    }
    return 0;
}

static void display_sim_map_host_fb(void) {
#ifndef MAP_ANONYMOUS
#ifdef MAP_ANON
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif
    void *mem = mmap((void *)(uintptr_t)DISPLAY_SIM_FB_BASE,
                     DISPLAY_SIM_MAP_SIZE, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (mem == MAP_FAILED) {
        return;
    }
    g_host_fb = mem;
}

__attribute__((constructor)) static void display_sim_host_init(void) {
    display_sim_map_host_fb();
#if !defined(__APPLE__)
    const char *display = getenv("DISPLAY");
    if (!display || !display[0]) {
        return;
    }
    pthread_t thread;
    if (pthread_create(&thread, 0, display_sim_x11_thread, 0) == 0) {
        pthread_detach(thread);
    }
#endif
}

#endif /* _WIN32 */
