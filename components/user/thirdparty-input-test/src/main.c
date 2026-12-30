/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 smoke test for the Wayland input stack built by ymake: libevdev,
 * mtdev, libudev-zero, libxkbcommon, Wayland and libinput.
 */

#include "libuser.h"

#include <stddef.h>
#include <string.h>

#include <libevdev/libevdev.h>
#include <libinput.h>
#include <libudev.h>
#include <mtdev-plumbing.h>
#include <wayland-util.h>
#include <xkbcommon/xkbcommon.h>

static void report_step(const char *name, int ok) {
    char line[128];
    oa_snprintf(line, sizeof(line), "[thirdparty-input-test] %s %s\n", name,
                ok ? "ok" : "fail");
    oa_puts(line);
}

static int test_evdev(void) {
    struct libevdev *dev = libevdev_new();
    if (!dev) {
        return 0;
    }
    libevdev_free(dev);
    return 1;
}

static int test_mtdev(void) {
    struct mtdev *dev = mtdev_new();
    if (!dev) {
        return 0;
    }
    mtdev_delete(dev);
    return 1;
}

static int test_udev(void) {
    struct udev *udev = udev_new();
    if (!udev) {
        return 0;
    }
    udev_unref(udev);
    return 1;
}

static int test_xkbcommon(void) {
    xkb_keysym_t sym = xkb_keysym_from_name("a", XKB_KEYSYM_NO_FLAGS);
    if (sym != XKB_KEY_a || xkb_keysym_to_utf32(sym) != 'a') {
        return 0;
    }
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
    if (!ctx) {
        return 0;
    }
    xkb_context_unref(ctx);
    return 1;
}

static int test_wayland(void) {
    struct wl_list list;
    struct wl_list node;
    wl_list_init(&list);
    wl_list_init(&node);
    wl_list_insert(&list, &node);
    int ok = !wl_list_empty(&list);
    wl_list_remove(&node);
    ok = ok && wl_list_empty(&list);
    return ok;
}

static int input_open(const char *path, int flags, void *user_data) {
    (void)path;
    (void)flags;
    (void)user_data;
    return -1;
}

static void input_close(int fd, void *user_data) {
    (void)fd;
    (void)user_data;
}

static int test_libinput(void) {
    struct libinput_interface interface;
    memset(&interface, 0, sizeof(interface));
    interface.open_restricted = input_open;
    interface.close_restricted = input_close;
    struct libinput *libinput = libinput_path_create_context(&interface, NULL);
    if (!libinput) {
        return 0;
    }
    libinput_unref(libinput);
    return 1;
}

int main(void) {
    oa_puts("[thirdparty-input-test] start\n");
    int evdev_ok = test_evdev();
    int mtdev_ok = test_mtdev();
    int udev_ok = test_udev();
    int xkb_ok = test_xkbcommon();
    int wayland_ok = test_wayland();
    int input_ok = test_libinput();
    report_step("evdev", evdev_ok);
    report_step("mtdev", mtdev_ok);
    report_step("udev", udev_ok);
    report_step("xkbcommon", xkb_ok);
    report_step("wayland", wayland_ok);
    report_step("libinput", input_ok);
    oa_puts("[thirdparty-input-test] ok\n");
    return evdev_ok && mtdev_ok && udev_ok && xkb_ok && wayland_ok &&
                   input_ok
               ? 0
               : 1;
}
