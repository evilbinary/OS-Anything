/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Offscreen Gallium clear/readback check through the freedreno/msm screen.
 */

#include <linux/types.h>

#include "util/u_inlines.h"
#include "compiler/glsl_types.h"
#include "freedreno_screen.h"
#include "oa_drm.h"
#include "oa_drm_msm.h"
#include "oa_mesa.h"

#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "tgsi/tgsi_parse.h"
#include "tgsi/tgsi_text.h"
#include "util/driconf.h"
#include "util/macros.h"
#include "util/xmlconfig.h"

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

static const driOptionDescription oa_dri_options[] = {
#include "gallium/drivers/freedreno/driinfo_freedreno.h"
};

extern int fd_mesa_debug;

#define OA_TEST_SIZE 64

static void (*g_oa_mesa_trace)(int);

void oa_mesa_set_trace(void (*progress)(int)) {
    g_oa_mesa_trace = progress;
}

void oa_mesa_trace(int stage) {
    if (g_oa_mesa_trace)
        g_oa_mesa_trace(stage);
}

static unsigned char g_oa_last_image[OA_TEST_SIZE * OA_TEST_SIZE * 4];

int oa_mesa_last_image(unsigned char *dst, unsigned long bytes) {
    const unsigned long need = sizeof(g_oa_last_image);
    if (!dst || bytes < need)
        return -22;
    memcpy(dst, g_oa_last_image, need);
    return 0;
}

struct oa_tri_vertex {
    float pos[4];
    float color[4];
};

static const struct oa_tri_vertex oa_tri_vertices[3] = {
    {{-1.0f, -1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    {{3.0f, -1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    {{-1.0f, 3.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
};

static const char *oa_tri_vs =
    "VERT\n"
    "DCL IN[0]\n"
    "DCL IN[1]\n"
    "DCL OUT[0], POSITION\n"
    "DCL OUT[1], COLOR\n"
    "0: MOV OUT[0], IN[0]\n"
    "1: MOV OUT[1], IN[1]\n"
    "2: END\n";

static const char *oa_tri_fs =
    "FRAG\n"
    "PROPERTY FS_COLOR0_WRITES_ALL_CBUFS 1\n"
    "DCL OUT[0], COLOR\n"
    "IMM[0] FLT32 { 1.0, 0.0, 0.0, 1.0 }\n"
    "0: MOV OUT[0], IMM[0]\n"
    "1: END\n";

static unsigned long long oa_gpu_param(int fd, uint32_t param) {
    struct oa_drm_msm_param req;
    memset(&req, 0, sizeof(req));
    req.param = param;
    if (drmIoctl(fd, OA_DRM_IOCTL_MSM_GET_PARAM, &req) != 0) {
        return ~0ULL;
    }
    return req.value;
}

int oa_mesa_offscreen_clear(oa_mesa_offscreen_result_t *out,
                            void (*progress)(int)) {
    if (!out) {
        return -22;
    }
    if (progress)
        progress(777777);
    memset(out, 0, sizeof(*out));
    out->fd = -1;
    int env_ok = setenv("FD_MESA_DEBUG", "notile", 1) == 0 ? 1 : 0;
    if (progress)
        progress(777778 + env_ok);
    glsl_type_singleton_init_or_ref();

    int rc = oa_drm_init();
    out->init_rc = rc;
    if (progress)
        progress(1);
    if (rc != 0) {
        return rc;
    }

    errno = 0;
    int fd = drmOpenWithType("msm", 0, DRM_NODE_RENDER);
    out->fd = fd;
    out->open_errno = errno;
    if (progress)
        progress(2);
    if (fd < 0) {
        return -19;
    }

    driOptionCache option_info;
    driOptionCache option_cache;
    driParseOptionInfo(&option_info, oa_dri_options,
                       ARRAY_SIZE(oa_dri_options));
    driParseConfigFiles(&option_cache, &option_info,
                        &(driConfigFileParseParams){
                            .driverName = "msm",
                        });
    struct pipe_screen_config config = {
        .options = &option_cache,
        .options_info = &option_info,
    };

    if (progress)
        progress(3);
    struct pipe_screen *screen = fd_screen_create(fd, &config, NULL);
    if (progress) {
        progress(800000 + env_ok);
        progress(900000 + (fd_mesa_debug & 0xffff));
    }
    out->screen_ok = screen != NULL;
    if (progress)
        progress(4);
    if (!screen) {
        driDestroyOptionCache(&option_cache);
        driDestroyOptionInfo(&option_info);
        (void)close(fd);
        return -19;
    }
    struct pipe_context *ctx = screen->context_create(screen, NULL, 0);
    out->context_ok = ctx != NULL;
    if (progress)
        progress(5);
    if (!ctx) {
        screen->destroy(screen);
        driDestroyOptionCache(&option_cache);
        driDestroyOptionInfo(&option_info);
        (void)close(fd);
        return -19;
    }

    struct pipe_resource tmpl;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.target = PIPE_TEXTURE_2D;
    tmpl.format = PIPE_FORMAT_R8G8B8A8_UNORM;
    tmpl.width0 = OA_TEST_SIZE;
    tmpl.height0 = OA_TEST_SIZE;
    tmpl.depth0 = 1;
    tmpl.array_size = 1;
    tmpl.last_level = 0;
    tmpl.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW;
    tmpl.usage = PIPE_USAGE_DEFAULT;

    struct pipe_resource *texture = screen->resource_create(screen, &tmpl);
    out->resource_ok = texture != NULL;
    if (progress)
        progress(6);
    if (!texture) {
        ctx->destroy(ctx);
        screen->destroy(screen);
        driDestroyOptionCache(&option_cache);
        driDestroyOptionInfo(&option_info);
        (void)close(fd);
        return -19;
    }

    struct pipe_surface surface;
    memset(&surface, 0, sizeof(surface));
    pipe_surface_init(ctx, &surface, texture, 0, 0);

    struct pipe_framebuffer_state fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = OA_TEST_SIZE;
    fb.height = OA_TEST_SIZE;
    fb.nr_cbufs = 1;
    fb.cbufs[0] = surface;
    ctx->set_framebuffer_state(ctx, &fb);

    union pipe_color_union color;
    color.f[0] = 0.25f;
    color.f[1] = 0.50f;
    color.f[2] = 0.75f;
    color.f[3] = 1.00f;
    ctx->clear(ctx, PIPE_CLEAR_COLOR, 0xf, 0, NULL, &color, 0.0, 0);
    out->clear_ok = 1;
    if (progress)
        progress(7);
    ctx->flush(ctx, NULL, 0);
    if (progress)
        progress(8);

    struct pipe_box box;
    memset(&box, 0, sizeof(box));
    box.width = OA_TEST_SIZE;
    box.height = OA_TEST_SIZE;
    box.depth = 1;
    struct pipe_transfer *transfer = NULL;
    const uint8_t *pixels = ctx->texture_map(
        ctx, texture, 0, PIPE_MAP_READ, &box, &transfer);
    if (pixels && transfer) {
        out->read_ok = 1;
        out->pixel[0] = pixels[0];
        out->pixel[1] = pixels[1];
        out->pixel[2] = pixels[2];
        out->pixel[3] = pixels[3];
        out->stride = transfer->stride;
        ctx->texture_unmap(ctx, transfer);
    }
    if (progress)
        progress(9);

    struct pipe_resource *vbuf = NULL;
    void *vs = NULL;
    void *fs = NULL;
    void *velems = NULL;
    void *rs_state = NULL;
    void *blend_state = NULL;
    void *dsa_state = NULL;

    struct pipe_resource vbuf_tmpl;
    memset(&vbuf_tmpl, 0, sizeof(vbuf_tmpl));
    vbuf_tmpl.target = PIPE_BUFFER;
    vbuf_tmpl.format = PIPE_FORMAT_R8_UNORM;
    vbuf_tmpl.width0 = sizeof(oa_tri_vertices);
    vbuf_tmpl.height0 = 1;
    vbuf_tmpl.depth0 = 1;
    vbuf_tmpl.array_size = 1;
    vbuf_tmpl.last_level = 0;
    vbuf_tmpl.bind = PIPE_BIND_VERTEX_BUFFER;
    vbuf_tmpl.usage = PIPE_USAGE_DEFAULT;
    vbuf = screen->resource_create(screen, &vbuf_tmpl);
    if (progress)
        progress(14);

    if (vbuf) {
        struct pipe_box vbox;
        memset(&vbox, 0, sizeof(vbox));
        vbox.width = sizeof(oa_tri_vertices);
        vbox.height = 1;
        vbox.depth = 1;
        struct pipe_transfer *vtransfer = NULL;
        void *vp = ctx->buffer_map(ctx, vbuf, 0, PIPE_MAP_WRITE, &vbox,
                                   &vtransfer);
        if (vp && vtransfer) {
            memcpy(vp, oa_tri_vertices, sizeof(oa_tri_vertices));
            ctx->buffer_unmap(ctx, vtransfer);
        } else if (vtransfer) {
            ctx->buffer_unmap(ctx, vtransfer);
        }
    }
    if (progress)
        progress(15);

    struct tgsi_token vs_toks[64];
    struct tgsi_token fs_toks[64];
    if (vbuf &&
        tgsi_text_translate(oa_tri_vs, vs_toks, ARRAY_SIZE(vs_toks)) &&
        tgsi_text_translate(oa_tri_fs, fs_toks, ARRAY_SIZE(fs_toks))) {
        struct pipe_shader_state vs_cso;
        struct pipe_shader_state fs_cso;
        memset(&vs_cso, 0, sizeof(vs_cso));
        memset(&fs_cso, 0, sizeof(fs_cso));
        vs_cso.tokens = vs_toks;
        fs_cso.tokens = fs_toks;
        vs = ctx->create_vs_state(ctx, &vs_cso);
        fs = ctx->create_fs_state(ctx, &fs_cso);
        if (progress)
            progress(16);

        struct pipe_rasterizer_state rs;
        memset(&rs, 0, sizeof(rs));
        rs.cull_face = PIPE_FACE_NONE;
        rs.fill_front = PIPE_POLYGON_MODE_FILL;
        rs.fill_back = PIPE_POLYGON_MODE_FILL;
        rs.scissor = 1;
        rs.half_pixel_center = 1;
        rs.bottom_edge_rule = 1;
        rs.depth_clip_near = 1;
        rs.depth_clip_far = 1;
        rs_state = ctx->create_rasterizer_state(ctx, &rs);

        struct pipe_blend_state blend;
        memset(&blend, 0, sizeof(blend));
        blend.rt[0].colormask = PIPE_MASK_RGBA;
        blend_state = ctx->create_blend_state(ctx, &blend);

        struct pipe_depth_stencil_alpha_state dsa;
        memset(&dsa, 0, sizeof(dsa));
        dsa_state = ctx->create_depth_stencil_alpha_state(ctx, &dsa);

        struct pipe_vertex_element ve[2];
        memset(ve, 0, sizeof(ve));
        ve[0].src_offset = 0;
        ve[0].vertex_buffer_index = 0;
        ve[0].src_format = PIPE_FORMAT_R32G32B32A32_FLOAT;
        ve[0].src_stride = sizeof(struct oa_tri_vertex);
        ve[1].src_offset = offsetof(struct oa_tri_vertex, color);
        ve[1].vertex_buffer_index = 0;
        ve[1].src_format = PIPE_FORMAT_R32G32B32A32_FLOAT;
        ve[1].src_stride = sizeof(struct oa_tri_vertex);
        velems = ctx->create_vertex_elements_state(ctx, 2, ve);
    }
    if (progress)
        progress(17);

    if (vbuf && vs && fs && velems && rs_state && blend_state && dsa_state) {
        struct pipe_scissor_state sc;
        memset(&sc, 0, sizeof(sc));
        sc.maxx = OA_TEST_SIZE;
        sc.maxy = OA_TEST_SIZE;
        ctx->set_scissor_states(ctx, 0, 1, &sc);

        struct pipe_viewport_state vp;
        memset(&vp, 0, sizeof(vp));
        vp.scale[0] = 0.5f * OA_TEST_SIZE;
        vp.scale[1] = -0.5f * OA_TEST_SIZE;
        vp.scale[2] = 0.5f;
        vp.translate[0] = 0.5f * OA_TEST_SIZE;
        vp.translate[1] = 0.5f * OA_TEST_SIZE;
        vp.translate[2] = 0.5f;
        ctx->set_viewport_states(ctx, 0, 1, &vp);

        ctx->bind_rasterizer_state(ctx, rs_state);
        ctx->bind_blend_state(ctx, blend_state);
        ctx->bind_depth_stencil_alpha_state(ctx, dsa_state);
        ctx->bind_vs_state(ctx, vs);
        ctx->bind_fs_state(ctx, fs);
        if (ctx->bind_gs_state)
            ctx->bind_gs_state(ctx, NULL);
        if (ctx->bind_tcs_state)
            ctx->bind_tcs_state(ctx, NULL);
        if (ctx->bind_tes_state)
            ctx->bind_tes_state(ctx, NULL);

        ctx->bind_vertex_elements_state(ctx, velems);
        struct pipe_vertex_buffer vb;
        memset(&vb, 0, sizeof(vb));
        vb.buffer.resource = vbuf;
        ctx->set_vertex_buffers(ctx, 1, &vb);
        if (progress)
            progress(18);

        struct pipe_draw_info info;
        memset(&info, 0, sizeof(info));
        info.mode = MESA_PRIM_TRIANGLES;
        info.instance_count = 1;
        struct pipe_draw_start_count_bias draw;
        memset(&draw, 0, sizeof(draw));
        draw.count = 3;
        for (unsigned i = 0; i < 64; i++)
            out->dbg_pre[i] = oa_gpu_param(fd, 0x110u + i);
        ctx->draw_vbo(ctx, &info, 0, NULL, &draw, 1);
        out->draw_ok = 1;
        if (progress)
            progress(19);
        ctx->flush(ctx, NULL, 0);
        if (progress)
            progress(20);

        struct pipe_box tbox;
        memset(&tbox, 0, sizeof(tbox));
        tbox.width = OA_TEST_SIZE;
        tbox.height = OA_TEST_SIZE;
        tbox.depth = 1;
        struct pipe_transfer *tt = NULL;
        const uint8_t *tri = ctx->texture_map(
            ctx, texture, 0, PIPE_MAP_READ, &tbox, &tt);
        if (progress)
            progress(701);
        out->fault_pre = oa_gpu_param(fd, 0x100);
        out->fault_post = oa_gpu_param(fd, 0x101);
        out->status_pre = oa_gpu_param(fd, 0x102);
        out->status_post = oa_gpu_param(fd, 0x103);
        for (unsigned i = 0; i < 32; i++) {
            out->dbg_post[i] = oa_gpu_param(fd, 0x110u + i);
            if (progress && (i & 3u) == 3u)
                progress(700 + (int)i);
        }
        if (progress)
            progress(702);
        if (progress)
            progress(21);
        if (tri && tt) {
            for (unsigned row = 0; row < OA_TEST_SIZE; row++) {
                const uint8_t *src = tri + row * tt->stride;
                unsigned char *dst =
                    g_oa_last_image + row * OA_TEST_SIZE * 4;
                unsigned int bytes = OA_TEST_SIZE * 4;
                if (bytes > tt->stride)
                    bytes = tt->stride;
                memcpy(dst, src, bytes);
            }
            const uint8_t *center =
                tri + (OA_TEST_SIZE / 2) * tt->stride +
                (OA_TEST_SIZE / 2) * 4;
            out->tri_pixel[0] = center[0];
            out->tri_pixel[1] = center[1];
            out->tri_pixel[2] = center[2];
            out->tri_pixel[3] = center[3];
            const uint8_t *corner =
                tri + (OA_TEST_SIZE - 1) * tt->stride + (OA_TEST_SIZE - 1) * 4;
            out->tri_corner[0] = corner[0];
            out->tri_corner[1] = corner[1];
            out->tri_corner[2] = corner[2];
            out->tri_corner[3] = corner[3];
            ctx->texture_unmap(ctx, tt);
        }
        if (progress)
            progress(22);
    }

    if (dsa_state)
        ctx->delete_depth_stencil_alpha_state(ctx, dsa_state);
    if (blend_state)
        ctx->delete_blend_state(ctx, blend_state);
    if (rs_state)
        ctx->delete_rasterizer_state(ctx, rs_state);
    if (velems)
        ctx->delete_vertex_elements_state(ctx, velems);
    if (fs)
        ctx->delete_fs_state(ctx, fs);
    if (vs)
        ctx->delete_vs_state(ctx, vs);
    pipe_resource_reference(&vbuf, NULL);
    if (progress)
        progress(23);

    pipe_resource_reference(&surface.texture, NULL);
    pipe_resource_reference(&texture, NULL);
    if (progress)
        progress(10);
    ctx->destroy(ctx);
    if (progress)
        progress(11);
    screen->destroy(screen);
    if (progress)
        progress(12);
    driDestroyOptionCache(&option_cache);
    driDestroyOptionInfo(&option_info);
    (void)close(fd);
    if (progress)
        progress(13);
    return out->read_ok ? 0 : -1;
}
