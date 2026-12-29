/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * GBM surface + EGL_PLATFORM_GBM_MESA + GLES2 shader/VBO triangle test on
 * the Mesa freedreno/Gallium port.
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
#include "gbm.h"
#include "libuser.h"
#include "mk.h"
#include "oa_drm.h"
#include "xf86drm.h"

static void gl_log(const char *text) {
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
    int ok = 1;
    int drm_fd = -1;
    (void)setenv("FD_MESA_DEBUG", "notile", 1);
    if (ok && oa_drm_init() != 0) {
        ok = 0;
        err = 0x6101;
    }
    if (ok) {
        drm_fd = drmOpenWithType("msm", (const char *)0, DRM_NODE_RENDER);
        if (drm_fd < 0) {
            ok = 0;
            err = 0x6102;
        }
    }
    struct gbm_device *gbm = (struct gbm_device *)0;
    if (ok) {
        gbm = gbm_create_device(drm_fd);
        if (!gbm) {
            ok = 0;
            err = 0x6103;
        }
    }
    struct gbm_surface *surf = (struct gbm_surface *)0;
    if (ok) {
        surf = gbm_surface_create(
            gbm, 128, 128, GBM_FORMAT_XRGB8888,
            GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
        if (!surf) {
            ok = 0;
            err = 0x6104;
        }
    }
    EGLDisplay dpy = EGL_NO_DISPLAY;
    EGLint major = 0, minor = 0;
    if (ok) {
        dpy = eglGetPlatformDisplay(EGL_PLATFORM_GBM_MESA, gbm,
                                    (const EGLAttrib *)0);
        if (dpy == EGL_NO_DISPLAY) {
            ok = 0;
            err = 0x6105;
        }
    }
    if (ok) {
        if (eglInitialize(dpy, &major, &minor) != EGL_TRUE ||
            eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
            ok = 0;
            err = eglGetError();
        }
    }

    EGLConfig config = (EGLConfig)0;
    EGLint ncfg = 0;
    if (ok) {
        EGLConfig cfgs[64];
        EGLint ncfgs = 0;
        if (eglGetConfigs(dpy, cfgs, 64, &ncfgs) != EGL_TRUE || ncfgs <= 0) {
            ok = 0;
            err = eglGetError();
        } else {
            for (EGLint i = 0; i < ncfgs; i++) {
                EGLint vid = 0, rt = 0, st = 0;
                eglGetConfigAttrib(dpy, cfgs[i], EGL_NATIVE_VISUAL_ID, &vid);
                eglGetConfigAttrib(dpy, cfgs[i], EGL_RENDERABLE_TYPE, &rt);
                eglGetConfigAttrib(dpy, cfgs[i], EGL_SURFACE_TYPE, &st);
                if (vid == (EGLint)GBM_FORMAT_XRGB8888 &&
                    (rt & EGL_OPENGL_ES2_BIT) && (st & EGL_WINDOW_BIT)) {
                    config = cfgs[i];
                    ncfg = 1;
                    break;
                }
            }
            if (!config) {
                ok = 0;
                err = 0x6106;
            }
        }
    }
    EGLSurface win = EGL_NO_SURFACE;
    if (ok) {
        win = eglCreateWindowSurface(dpy, config, (EGLNativeWindowType)surf,
                                     (const EGLint *)0);
        if (win == EGL_NO_SURFACE) {
            ok = 0;
            err = eglGetError();
            if (err == EGL_SUCCESS) {
                err = 0x6201;
            }
        }
    }
    EGLint ctx_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = EGL_NO_CONTEXT;
    if (ok) {
        ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, ctx_attribs);
        if (ctx == EGL_NO_CONTEXT) {
            ok = 0;
            err = eglGetError();
            if (err == EGL_SUCCESS) {
                err = 0x6202;
            }
        }
    }
    if (ok) {
        if (eglMakeCurrent(dpy, win, win, ctx) != EGL_TRUE) {
            ok = 0;
            err = eglGetError();
            if (err == EGL_SUCCESS) {
                err = 0x6203;
            }
        }
    }

    unsigned char center[4] = {0, 0, 0, 0};
    unsigned char corner[4] = {0, 0, 0, 0};
    const char *renderer = "?";
    int gl_pix_ok = 1;
    if (ok) {
        GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        const char *vs_src =
            "attribute vec4 pos; attribute vec4 color; uniform mat4 mvp; "
            "varying vec4 v_color; void main(){ gl_Position = mvp * pos; "
            "v_color = color; }";
        glShaderSource(vs, 1, &vs_src, (const GLint *)0);
        glCompileShader(vs);
        GLint vs_ok = 0;
        glGetShaderiv(vs, GL_COMPILE_STATUS, &vs_ok);
        if (!vs_ok) {
            char info[256];
            glGetShaderInfoLog(vs, sizeof(info), (GLsizei *)0, info);
            gl_log(info);
            ok = 0;
            err = 0x6109;
        }
        GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        const char *fs_src =
            "precision mediump float; varying vec4 v_color; "
            "void main(){ gl_FragColor = v_color; }";
        glShaderSource(fs, 1, &fs_src, (const GLint *)0);
        glCompileShader(fs);
        GLint fs_ok = 0;
        glGetShaderiv(fs, GL_COMPILE_STATUS, &fs_ok);
        if (!fs_ok) {
            char info[256];
            glGetShaderInfoLog(fs, sizeof(info), (GLsizei *)0, info);
            gl_log(info);
            ok = 0;
            err = 0x610a;
        }
        GLuint prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        GLint link_ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &link_ok);
        if (!link_ok) {
            char info[256];
            glGetProgramInfoLog(prog, sizeof(info), (GLsizei *)0, info);
            gl_log(info);
            ok = 0;
            err = 0x610b;
        }
        glUseProgram(prog);
        GLint pos_loc = glGetAttribLocation(prog, "pos");
        GLint col_loc = glGetAttribLocation(prog, "color");
        GLint mvp_loc = glGetUniformLocation(prog, "mvp");
        renderer = (const char *)glGetString(GL_RENDERER);
        if (!renderer) {
            renderer = "?";
        }
        if (pos_loc != 0 || col_loc != 1 || mvp_loc < 0) {
            ok = 0;
            err = 0x6204;
        }

        static const GLfloat mvp[16] = {
            1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
        };
        glUniformMatrix4fv(mvp_loc, 1, GL_FALSE, mvp);
        glViewport(0, 0, 128, 128);
        glEnable(GL_DEPTH_TEST);
        glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        static const GLfloat verts[] = {
            -0.75f, -0.75f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
             0.75f, -0.75f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
             0.0f,   0.75f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
        };
        GLuint vbo = 0;
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
        glEnableVertexAttribArray(pos_loc);
        glVertexAttribPointer(pos_loc, 4, GL_FLOAT, GL_FALSE, 32,
                              (const void *)0);
        glEnableVertexAttribArray(col_loc);
        glVertexAttribPointer(col_loc, 4, GL_FLOAT, GL_FALSE, 32,
                              (const void *)16);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFinish();
        glReadPixels(63, 63, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center);
        glReadPixels(2, 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, corner);
        gl_pix_ok = close_enough(center[0], 255) &&
                    close_enough(center[1], 0) &&
                    close_enough(center[2], 0) && center[3] == 255 &&
                    close_enough(corner[0], 0) &&
                    close_enough(corner[1], 0) &&
                    close_enough(corner[2], 255) &&
                    corner[3] == 255;
        if (!gl_pix_ok && err == EGL_SUCCESS) {
            err = 0x6301;
        }
        if (eglSwapBuffers(dpy, win) != EGL_TRUE) {
            ok = 0;
            err = eglGetError();
            if (err == EGL_SUCCESS) {
                err = 0x6302;
            }
        }
    }

    struct gbm_bo *bo = (struct gbm_bo *)0;
    uint32_t bo_stride = 0;
    uint32_t bo_format = 0;
    uint32_t bo_handle = 0;
    int bo_ok = 1;
    if (ok) {
        bo = gbm_surface_lock_front_buffer(surf);
        if (!bo) {
            bo_ok = 0;
            err = 0x6107;
        } else {
            bo_stride = gbm_bo_get_stride(bo);
            bo_format = gbm_bo_get_format(bo);
            bo_handle = gbm_bo_get_handle(bo).u32;
            bo_ok = gbm_bo_get_width(bo) == 128 &&
                    gbm_bo_get_height(bo) == 128 &&
                    bo_stride == 128 * 4 &&
                    bo_format == GBM_FORMAT_XRGB8888 && bo_handle != 0;
            if (!bo_ok) {
                err = 0x6108;
            }
            gbm_surface_release_buffer(surf, bo);
        }
    }
    ok = ok && gl_pix_ok && bo_ok;

    oa_snprintf(line, sizeof(line),
                "[mesa-gles-test] %s egl=%d.%d cfg=%d center=%02x%02x%02x%02x "
                "corner=%02x%02x%02x%02x bo=%x stride=%u handle=%x "
                "err=%x renderer=%s",
                ok ? "ok" : "failed", major, minor, ncfg, center[0],
                center[1], center[2], center[3], corner[0], corner[1],
                corner[2], corner[3], (unsigned int)bo_format,
                (unsigned int)bo_stride, (unsigned int)bo_handle,
                (unsigned int)err, renderer);
    gl_log(line);

    long fd = fs_open("/fat/GLES_TEST.TXT",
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
    if (win != EGL_NO_SURFACE) {
        (void)eglDestroySurface(dpy, win);
    }
    if (dpy != EGL_NO_DISPLAY) {
        (void)eglTerminate(dpy);
    }
    if (surf) {
        gbm_surface_destroy(surf);
    }
    if (gbm) {
        gbm_device_destroy(gbm);
    }
    if (drm_fd >= 0) {
        (void)drmClose(drm_fd);
    }
    return ok ? 0 : 1;
}
