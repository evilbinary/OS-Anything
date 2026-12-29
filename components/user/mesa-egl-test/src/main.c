/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * EGL 1.5 surfaceless + GLES2 pbuffer test on the Mesa freedreno/Gallium port.
 */
#include <stdlib.h>
#include <string.h>

#ifndef __unix__
#define __unix__ 1
#endif

#include "EGL/egl.h"
#include "EGL/eglext.h"
#include "GLES2/gl2.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

static void egl_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write(text, strlen(text));
        (void)mk_console_write("\n", 1);
    }
}

static int close_enough(unsigned char value, int expected) {
    int d = (int)value - expected;
    if (d < 0) {
        d = -d;
    }
    return d <= 3;
}

int main(void) {
    char line[320];
    EGLint err = EGL_SUCCESS;
    (void)setenv("FD_MESA_DEBUG", "notile", 1);
    EGLDisplay dpy = eglGetPlatformDisplay(
        EGL_PLATFORM_SURFACELESS_MESA, (void *)0, (const EGLAttrib *)0);
    EGLint major = 0, minor = 0;
    int ok = dpy != EGL_NO_DISPLAY &&
             eglInitialize(dpy, &major, &minor) == EGL_TRUE &&
             eglBindAPI(EGL_OPENGL_ES_API) == EGL_TRUE;
    if (!ok) {
        err = eglGetError();
    }
    EGLint cfg_attribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_NONE,
    };
    EGLConfig config = (EGLConfig)0;
    EGLint ncfg = 0;
    if (ok) {
        ok = eglChooseConfig(dpy, cfg_attribs, &config, 1, &ncfg) == EGL_TRUE &&
             ncfg >= 1 && config != (EGLConfig)0;
        if (!ok) {
            err = eglGetError();
        }
    }
    EGLint pb_attribs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    EGLSurface surf = EGL_NO_SURFACE;
    if (ok) {
        surf = eglCreatePbufferSurface(dpy, config, pb_attribs);
        ok = surf != EGL_NO_SURFACE;
        if (!ok) {
            err = eglGetError();
        }
    }
    EGLint ctx_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = EGL_NO_CONTEXT;
    if (ok) {
        ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, ctx_attribs);
        ok = ctx != EGL_NO_CONTEXT;
        if (!ok) {
            err = eglGetError();
        }
    }
    if (ok) {
        ok = eglMakeCurrent(dpy, surf, surf, ctx) == EGL_TRUE;
        if (!ok) {
            err = eglGetError();
        }
    }
    unsigned char center[4] = {0, 0, 0, 0};
    const char *renderer = "?";
    if (ok) {
        glClearColor(0.25f, 0.50f, 0.75f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glFinish();
        glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center);
        renderer = (const char *)glGetString(GL_RENDERER);
        if (!renderer) {
            renderer = "?";
        }
        ok = close_enough(center[0], 64) && close_enough(center[1], 128) &&
             close_enough(center[2], 191) && center[3] == 255;
    }
    oa_snprintf(line, sizeof(line),
                "[mesa-egl-test] %s egl=%d.%d cfg=%d center=%02x%02x%02x%02x "
                "err=%x renderer=%s",
                ok ? "ok" : "failed", major, minor, ncfg, center[0],
                center[1], center[2], center[3], (unsigned int)err, renderer);
    egl_log(line);

    long fd = fs_open("/fat/EGL_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_write(fd, "\n", 1);
        (void)fs_close(fd);
    }
    if (ctx != EGL_NO_CONTEXT) {
        (void)eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE,
                             EGL_NO_CONTEXT);
        (void)eglDestroyContext(dpy, ctx);
    }
    if (surf != EGL_NO_SURFACE) {
        (void)eglDestroySurface(dpy, surf);
    }
    if (dpy != EGL_NO_DISPLAY) {
        (void)eglTerminate(dpy);
    }
    return ok ? 0 : 1;
}
