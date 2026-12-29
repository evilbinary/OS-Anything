/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Thin C ABI exposed by the Mesa port archive for OSA test applications.
 */

#ifndef OA_MESA_H
#define OA_MESA_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int init_rc;
    int open_fd;
    int open_errno;
    int version_ok;
    int version_minor;
    int dev_ok;
    int dev_errno;
    int pipe_ok;
    int pipe_errno;
    int param_ok;
    int bo_ok;
    int bo_errno;
    int map_ok;
    int map_errno;
    unsigned long long gpu_id;
    unsigned long long chip_id;
    unsigned long long gmem;
    unsigned int magic;
} oa_mesa_winsys_probe_t;

int oa_mesa_winsys_probe(oa_mesa_winsys_probe_t *out);

typedef struct {
    int init_rc;
    int fd;
    int open_errno;
    int screen_ok;
    int context_ok;
    int resource_ok;
    int clear_ok;
    int read_ok;
    int draw_ok;
    unsigned int stride;
    unsigned char pixel[4];
    unsigned char tri_pixel[4];
    unsigned char tri_corner[4];
    unsigned long long fault_pre;
    unsigned long long fault_post;
    unsigned long long status_pre;
    unsigned long long status_post;
    unsigned long long dbg_pre[64];
    unsigned long long dbg_post[64];
} oa_mesa_offscreen_result_t;

int oa_mesa_offscreen_clear(oa_mesa_offscreen_result_t *out,
                            void (*progress)(int));

/* Copy the last offscreen 64x64 RGBA readback (row-major, 4 bytes/px). */
int oa_mesa_last_image(unsigned char *dst, unsigned long bytes);

/* Reusable 3D teapot renderer: draws a lit, depth-tested Utah teapot into an
 * offscreen RGBA texture and reads it back row-major for presentation. */
typedef struct oa_mesa_teapot oa_mesa_teapot_t;
oa_mesa_teapot_t *oa_mesa_teapot_create(unsigned int width,
                                         unsigned int height);
int oa_mesa_teapot_render(oa_mesa_teapot_t *r, float yaw_degrees,
                          unsigned char *rgba, unsigned long bytes);
void oa_mesa_teapot_destroy(oa_mesa_teapot_t *r);

void oa_mesa_set_trace(void (*progress)(int));
void oa_mesa_trace(int stage);

#ifdef __cplusplus
}
#endif

#endif
