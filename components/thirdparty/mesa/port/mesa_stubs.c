/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Link-time stubs for freedreno generations/tools that we do not compile.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

struct pipe_screen;
struct nir_shader_compiler_options;
struct dri_drawable;
struct hud_context;
struct cso_context;
struct pipe_context;
struct pipe_resource;
struct util_queue_monitoring;
struct st_context;
typedef void (*hud_st_invalidate_state_func)(struct st_context *st,
                                             unsigned flags);

void fd2_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd3_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd4_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd5_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

const struct nir_shader_compiler_options *ir2_get_compiler_options(void) {
    return 0;
}

struct dri_screen;
void *drisw_init_screen(struct dri_screen *screen, int inferred) {
    (void)screen;
    (void)inferred;
    return 0;
}

void drisw_init_drawable(struct dri_drawable *drawable, bool is_pixmap,
                         int alpha_bits) {
    (void)drawable;
    (void)is_pixmap;
    (void)alpha_bits;
}

struct hud_context *hud_create(struct cso_context *cso,
                               struct hud_context *share,
                               struct st_context *st,
                               hud_st_invalidate_state_func invalidate) {
    (void)cso;
    (void)share;
    (void)st;
    (void)invalidate;
    return 0;
}

void hud_destroy(struct hud_context *hud, struct cso_context *cso) {
    (void)hud;
    (void)cso;
}

void hud_run(struct hud_context *hud, struct cso_context *cso,
             struct pipe_resource *tex) {
    (void)hud;
    (void)cso;
    (void)tex;
}

void hud_record_only(struct hud_context *hud, struct pipe_context *pipe) {
    (void)hud;
    (void)pipe;
}

void hud_add_queue_for_monitoring(struct hud_context *hud,
                                  struct util_queue_monitoring *queue_info) {
    (void)hud;
    (void)queue_info;
}

void _mesa_unpack_astc_2d_ldr(unsigned char *dst_row, unsigned dst_stride,
                              const unsigned char *src_row,
                              unsigned src_stride, unsigned src_width,
                              unsigned src_height, unsigned format) {
    (void)dst_row;
    (void)dst_stride;
    (void)src_row;
    (void)src_stride;
    (void)src_width;
    (void)src_height;
    (void)format;
}

void _mesa_init_astc_decoder_luts(void *holder) {
    (void)holder;
}

void *_mesa_get_astc_decoder_partition_table(unsigned int block_width,
                                             unsigned int block_height,
                                             unsigned int *lut_width,
                                             unsigned int *lut_height) {
    (void)block_width;
    (void)block_height;
    if (lut_width) {
        *lut_width = 0;
    }
    if (lut_height) {
        *lut_height = 0;
    }
    return 0;
}

void trace_dumping_start_locked(void) {}
void trace_dumping_stop_locked(void) {}
int trace_dumping_enabled_locked(void) { return 0; }
