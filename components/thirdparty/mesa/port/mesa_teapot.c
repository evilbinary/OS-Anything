/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * Reusable Mesa/freedreno 3D teapot renderer.  The Utah teapot is
 * tessellated from its 32 bicubic Bezier patches on the CPU, uploaded once,
 * and drawn with a real vertex transform, perspective projection, per-pixel
 * lighting and a depth buffer into an offscreen RGBA texture.
 */

#include <linux/types.h>

#include "util/u_inlines.h"
#include "compiler/glsl_types.h"
#include "compiler/shader_enums.h"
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

#include "mesa_teapot_data.h"

extern float sqrtf(float x);
extern float sinf(float x);
extern float cosf(float x);

static const driOptionDescription oa_teapot_dri_options[] = {
#include "gallium/drivers/freedreno/driinfo_freedreno.h"
};

#define OA_TEAPOT_SEGMENTS 8
#define OA_TEAPOT_VERTEX_COUNT \
    (OA_TEAPOT_PATCH_COUNT * OA_TEAPOT_SEGMENTS * OA_TEAPOT_SEGMENTS * 6)

struct oa_teapot_vertex {
    float pos[4];
    float normal[4];
};

struct oa_mesa_teapot {
    unsigned int width;
    unsigned int height;
    unsigned int vertex_count;
    int fd;
    struct pipe_screen *screen;
    struct pipe_context *ctx;
    struct pipe_resource *color_tex;
    struct pipe_resource *depth_tex;
    struct pipe_surface color_surf;
    struct pipe_surface depth_surf;
    struct pipe_resource *vbuf;
    void *vs;
    void *fs;
    void *velems;
    void *rs_state;
    void *blend_state;
    void *dsa_state;
    driOptionCache option_info;
    driOptionCache option_cache;
    int options_info_ready;
    int options_cache_ready;
};

static const char *oa_teapot_vs_src =
    "VERT\n"
    "DCL IN[0..1]\n"
    "DCL OUT[0], POSITION\n"
    "DCL OUT[1], GENERIC[0]\n"
    "DCL CONST[0][0..6]\n"
    "DCL TEMP[0..1]\n"
    "DP4 TEMP[0].x, IN[0], CONST[0][0]\n"
    "DP4 TEMP[0].y, IN[0], CONST[0][1]\n"
    "DP4 TEMP[0].z, IN[0], CONST[0][2]\n"
    "DP4 TEMP[0].w, IN[0], CONST[0][3]\n"
    "MOV OUT[0], TEMP[0]\n"
    "DP3 TEMP[1].x, IN[1], CONST[0][4]\n"
    "DP3 TEMP[1].y, IN[1], CONST[0][5]\n"
    "DP3 TEMP[1].z, IN[1], CONST[0][6]\n"
    "MOV OUT[1].xyz, TEMP[1]\n"
    "MOV OUT[1].w, TEMP[0].wwww\n"
    "END\n";

static const char *oa_teapot_fs_src =
    "FRAG\n"
    "PROPERTY FS_COLOR0_WRITES_ALL_CBUFS 1\n"
    "DCL IN[0], GENERIC[0], PERSPECTIVE\n"
    "DCL OUT[0], COLOR\n"
    "DCL CONST[0][0..4]\n"
    "DCL TEMP[0..4]\n"
    "IMM[0] FLT32 { 0.0, 1.0, 0.0, 0.0 }\n"
    "IMM[1] FLT32 { 0.000001, 0.0, 0.0, 0.0 }\n"
    "DP3 TEMP[1].x, IN[0], IN[0]\n"
    "MAX TEMP[1].x, TEMP[1].xxxx, IMM[1].xxxx\n"
    "RSQ TEMP[1].x, TEMP[1].xxxx\n"
    "MUL TEMP[0].xyz, IN[0], TEMP[1].xxxx\n"
    "DP3 TEMP[1].x, TEMP[0], CONST[0][0]\n"
    "MAX TEMP[1].x, TEMP[1].xxxx, IMM[0].xxxx\n"
    "ADD TEMP[2].xyz, CONST[0][0], CONST[0][4]\n"
    "DP3 TEMP[2].w, TEMP[2], TEMP[2]\n"
    "MAX TEMP[2].w, TEMP[2].wwww, IMM[1].xxxx\n"
    "RSQ TEMP[2].w, TEMP[2].wwww\n"
    "MUL TEMP[2].xyz, TEMP[2], TEMP[2].wwww\n"
    "DP3 TEMP[3].x, TEMP[0], TEMP[2]\n"
    "MAX TEMP[3].x, TEMP[3].xxxx, IMM[0].xxxx\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].xxxx\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].xxxx\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].xxxx\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].xxxx\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, CONST[0][3].yyyy\n"
    "ADD TEMP[1].x, TEMP[1].xxxx, CONST[0][3].xxxx\n"
    "MUL TEMP[4].xyz, CONST[0][1], TEMP[1].xxxx\n"
    "MAD TEMP[4].xyz, CONST[0][2], TEMP[3].xxxx, TEMP[4]\n"
    "MOV TEMP[4].w, IMM[0].yyyy\n"
    "MOV OUT[0], TEMP[4]\n"
    "END\n";

static void oa_teapot_basis(float t, float b[4], float db[4]) {
    float u = 1.0f - t;
    b[0] = u * u * u;
    b[1] = 3.0f * t * u * u;
    b[2] = 3.0f * t * t * u;
    b[3] = t * t * t;
    db[0] = -3.0f * u * u;
    db[1] = 3.0f * u * u - 6.0f * u * t;
    db[2] = 6.0f * u * t - 3.0f * t * t;
    db[3] = 3.0f * t * t;
}

static void oa_teapot_eval(const unsigned short patch[16], float u, float v,
                           float pos[3], float n[3]) {
    float bu[4], bv[4], dbu[4], dbv[4];
    oa_teapot_basis(u, bu, dbu);
    oa_teapot_basis(v, bv, dbv);
    pos[0] = pos[1] = pos[2] = 0.0f;
    float du[3] = {0.0f, 0.0f, 0.0f};
    float dv[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            const float *c = oa_teapot_control[patch[i * 4 + j]];
            float w = bu[i] * bv[j];
            float wu = dbu[i] * bv[j];
            float wv = bu[i] * dbv[j];
            for (int k = 0; k < 3; k++) {
                pos[k] += c[k] * w;
                du[k] += c[k] * wu;
                dv[k] += c[k] * wv;
            }
        }
    }
    n[0] = du[1] * dv[2] - du[2] * dv[1];
    n[1] = du[2] * dv[0] - du[0] * dv[2];
    n[2] = du[0] * dv[1] - du[1] * dv[0];
    float len2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    if (len2 > 1.0e-12f) {
        float inv = 1.0f / sqrtf(len2);
        n[0] *= inv;
        n[1] *= inv;
        n[2] *= inv;
    } else {
        n[0] = 0.0f;
        n[1] = 0.0f;
        n[2] = 1.0f;
    }
}

static void oa_teapot_vertex_fill(struct oa_teapot_vertex *v,
                                  const float pos[3], const float n[3]) {
    /* Center and normalize the teapot dimensions; the model matrix rotates
     * z-up to y-up and applies the per-frame yaw. */
    const float cx = 0.2625f;
    const float cz = 1.575f;
    const float scale = 0.72f;
    v->pos[0] = (pos[0] - cx) * scale;
    v->pos[1] = pos[1] * scale;
    v->pos[2] = (pos[2] - cz) * scale;
    v->pos[3] = 1.0f;
    v->normal[0] = n[0];
    v->normal[1] = n[1];
    v->normal[2] = n[2];
    v->normal[3] = 0.0f;
}

static int oa_teapot_build_mesh(struct oa_teapot_vertex *out) {
    unsigned int count = 0;
    for (unsigned int p = 0; p < OA_TEAPOT_PATCH_COUNT; p++) {
        const unsigned short *patch = oa_teapot_patches[p];
        float center_pos[3], center_n[3];
        oa_teapot_eval(patch, 0.5f, 0.5f, center_pos, center_n);
        float dx = center_pos[0];
        float dy = center_pos[1];
        float dz = center_pos[2] - 1.5f;
        int flip = center_n[0] * dx + center_n[1] * dy + center_n[2] * dz < 0.0f;
        for (int i = 0; i < OA_TEAPOT_SEGMENTS; i++) {
            float u0 = (float)i / OA_TEAPOT_SEGMENTS;
            float u1 = (float)(i + 1) / OA_TEAPOT_SEGMENTS;
            for (int j = 0; j < OA_TEAPOT_SEGMENTS; j++) {
                float v0 = (float)j / OA_TEAPOT_SEGMENTS;
                float v1 = (float)(j + 1) / OA_TEAPOT_SEGMENTS;
                struct oa_teapot_vertex v00, v10, v01, v11;
                float pos[3], n[3];
                oa_teapot_eval(patch, u0, v0, pos, n);
                if (flip) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
                oa_teapot_vertex_fill(&v00, pos, n);
                oa_teapot_eval(patch, u1, v0, pos, n);
                if (flip) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
                oa_teapot_vertex_fill(&v10, pos, n);
                oa_teapot_eval(patch, u0, v1, pos, n);
                if (flip) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
                oa_teapot_vertex_fill(&v01, pos, n);
                oa_teapot_eval(patch, u1, v1, pos, n);
                if (flip) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
                oa_teapot_vertex_fill(&v11, pos, n);
                if (!flip) {
                    out[count++] = v00;
                    out[count++] = v10;
                    out[count++] = v11;
                    out[count++] = v00;
                    out[count++] = v11;
                    out[count++] = v01;
                } else {
                    out[count++] = v00;
                    out[count++] = v11;
                    out[count++] = v10;
                    out[count++] = v00;
                    out[count++] = v01;
                    out[count++] = v11;
                }
            }
        }
    }
    return count == OA_TEAPOT_VERTEX_COUNT ? 0 : -1;
}

static int oa_teapot_upload_mesh(struct oa_mesa_teapot *r) {
    struct oa_teapot_vertex *mesh =
        (struct oa_teapot_vertex *)malloc(sizeof(*mesh) *
                                          OA_TEAPOT_VERTEX_COUNT);
    if (!mesh) {
        return -12;
    }
    int rc = oa_teapot_build_mesh(mesh);
    if (rc != 0) {
        free(mesh);
        return rc;
    }
    struct pipe_resource tmpl;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.target = PIPE_BUFFER;
    tmpl.format = PIPE_FORMAT_R8_UNORM;
    tmpl.width0 = OA_TEAPOT_VERTEX_COUNT * sizeof(*mesh);
    tmpl.height0 = 1;
    tmpl.depth0 = 1;
    tmpl.array_size = 1;
    tmpl.last_level = 0;
    tmpl.bind = PIPE_BIND_VERTEX_BUFFER;
    tmpl.usage = PIPE_USAGE_DEFAULT;
    r->vbuf = r->screen->resource_create(r->screen, &tmpl);
    if (!r->vbuf) {
        free(mesh);
        return -12;
    }
    struct pipe_box box;
    memset(&box, 0, sizeof(box));
    box.width = (unsigned int)tmpl.width0;
    box.height = 1;
    box.depth = 1;
    struct pipe_transfer *transfer = NULL;
    void *dst = r->ctx->buffer_map(r->ctx, r->vbuf, 0, PIPE_MAP_WRITE, &box,
                                   &transfer);
    if (!dst || !transfer) {
        if (transfer) {
            r->ctx->buffer_unmap(r->ctx, transfer);
        }
        free(mesh);
        return -12;
    }
    memcpy(dst, mesh, (size_t)tmpl.width0);
    r->ctx->buffer_unmap(r->ctx, transfer);
    free(mesh);
    r->vertex_count = OA_TEAPOT_VERTEX_COUNT;
    return 0;
}

static int oa_teapot_create_states(struct oa_mesa_teapot *r) {
    struct tgsi_token vs_toks[512];
    struct tgsi_token fs_toks[512];
    if (!tgsi_text_translate(oa_teapot_vs_src, vs_toks,
                             ARRAY_SIZE(vs_toks))) {
        oa_mesa_trace(120);
        return -22;
    }
    oa_mesa_trace(121);
    if (!tgsi_text_translate(oa_teapot_fs_src, fs_toks,
                             ARRAY_SIZE(fs_toks))) {
        oa_mesa_trace(122);
        return -22;
    }
    oa_mesa_trace(123);
    struct pipe_shader_state vs_cso;
    struct pipe_shader_state fs_cso;
    memset(&vs_cso, 0, sizeof(vs_cso));
    memset(&fs_cso, 0, sizeof(fs_cso));
    vs_cso.tokens = vs_toks;
    fs_cso.tokens = fs_toks;
    r->vs = r->ctx->create_vs_state(r->ctx, &vs_cso);
    oa_mesa_trace(r->vs ? 124 : 125);
    r->fs = r->ctx->create_fs_state(r->ctx, &fs_cso);
    oa_mesa_trace(r->fs ? 126 : 127);
    if (!r->vs || !r->fs) {
        return -22;
    }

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
    r->rs_state = r->ctx->create_rasterizer_state(r->ctx, &rs);
    oa_mesa_trace(r->rs_state ? 128 : 129);

    struct pipe_blend_state blend;
    memset(&blend, 0, sizeof(blend));
    blend.rt[0].colormask = PIPE_MASK_RGBA;
    r->blend_state = r->ctx->create_blend_state(r->ctx, &blend);

    struct pipe_depth_stencil_alpha_state dsa;
    memset(&dsa, 0, sizeof(dsa));
    dsa.depth_enabled = 1;
    dsa.depth_writemask = 1;
    dsa.depth_func = PIPE_FUNC_LESS;
    r->dsa_state = r->ctx->create_depth_stencil_alpha_state(r->ctx, &dsa);
    oa_mesa_trace(r->dsa_state ? 130 : 131);

    struct pipe_vertex_element ve[2];
    memset(ve, 0, sizeof(ve));
    ve[0].src_offset = 0;
    ve[0].vertex_buffer_index = 0;
    ve[0].src_format = PIPE_FORMAT_R32G32B32A32_FLOAT;
    ve[0].src_stride = sizeof(struct oa_teapot_vertex);
    ve[1].src_offset = offsetof(struct oa_teapot_vertex, normal);
    ve[1].vertex_buffer_index = 0;
    ve[1].src_format = PIPE_FORMAT_R32G32B32A32_FLOAT;
    ve[1].src_stride = sizeof(struct oa_teapot_vertex);
    r->velems = r->ctx->create_vertex_elements_state(r->ctx, 2, ve);
    oa_mesa_trace(r->velems ? 132 : 133);
    if (!r->rs_state || !r->blend_state || !r->dsa_state || !r->velems) {
        return -12;
    }
    return 0;
}

oa_mesa_teapot_t *oa_mesa_teapot_create(unsigned int width,
                                         unsigned int height) {
    if (width == 0 || height == 0) {
        return NULL;
    }
    struct oa_mesa_teapot *r =
        (struct oa_mesa_teapot *)calloc(1, sizeof(*r));
    if (!r) {
        return NULL;
    }
    r->width = width;
    r->height = height;
    r->fd = -1;
    (void)setenv("FD_MESA_DEBUG", "notile", 1);
    glsl_type_singleton_init_or_ref();

    if (oa_drm_init() != 0) {
        oa_mesa_trace(101);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(102);
    r->fd = drmOpenWithType("msm", 0, DRM_NODE_RENDER);
    if (r->fd < 0) {
        oa_mesa_trace(103);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(104);
    driParseOptionInfo(&r->option_info, oa_teapot_dri_options,
                       ARRAY_SIZE(oa_teapot_dri_options));
    r->options_info_ready = 1;
    driParseConfigFiles(&r->option_cache, &r->option_info,
                        &(driConfigFileParseParams){
                            .driverName = "msm",
                        });
    r->options_cache_ready = 1;
    struct pipe_screen_config config = {
        .options = &r->option_cache,
        .options_info = &r->option_info,
    };
    r->screen = fd_screen_create(r->fd, &config, NULL);
    if (!r->screen) {
        oa_mesa_trace(105);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(106);
    r->ctx = r->screen->context_create(r->screen, NULL, 0);
    if (!r->ctx) {
        oa_mesa_trace(107);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(108);

    struct pipe_resource tmpl;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.target = PIPE_TEXTURE_2D;
    tmpl.format = PIPE_FORMAT_R8G8B8A8_UNORM;
    tmpl.width0 = width;
    tmpl.height0 = height;
    tmpl.depth0 = 1;
    tmpl.array_size = 1;
    tmpl.last_level = 0;
    tmpl.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW |
                PIPE_BIND_LINEAR;
    tmpl.usage = PIPE_USAGE_DEFAULT;
    r->color_tex = r->screen->resource_create(r->screen, &tmpl);
    if (!r->color_tex) {
        oa_mesa_trace(109);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(110);
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.target = PIPE_TEXTURE_2D;
    tmpl.format = PIPE_FORMAT_Z24_UNORM_S8_UINT;
    tmpl.width0 = width;
    tmpl.height0 = height;
    tmpl.depth0 = 1;
    tmpl.array_size = 1;
    tmpl.last_level = 0;
    tmpl.bind = PIPE_BIND_DEPTH_STENCIL;
    tmpl.usage = PIPE_USAGE_DEFAULT;
    r->depth_tex = r->screen->resource_create(r->screen, &tmpl);
    if (!r->depth_tex) {
        oa_mesa_trace(111);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(112);
    pipe_surface_init(r->ctx, &r->color_surf, r->color_tex, 0, 0);
    pipe_surface_init(r->ctx, &r->depth_surf, r->depth_tex, 0, 0);

    struct pipe_framebuffer_state fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = width;
    fb.height = height;
    fb.nr_cbufs = 1;
    fb.cbufs[0] = r->color_surf;
    fb.zsbuf = r->depth_surf;
    r->ctx->set_framebuffer_state(r->ctx, &fb);

    oa_mesa_trace(113);
    int upload_rc = oa_teapot_upload_mesh(r);
    if (upload_rc != 0) {
        oa_mesa_trace(114);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(115);
    int state_rc = oa_teapot_create_states(r);
    if (state_rc != 0) {
        oa_mesa_trace(116);
        oa_mesa_teapot_destroy(r);
        return NULL;
    }
    oa_mesa_trace(117);

    struct pipe_scissor_state sc;
    memset(&sc, 0, sizeof(sc));
    sc.maxx = width;
    sc.maxy = height;
    r->ctx->set_scissor_states(r->ctx, 0, 1, &sc);

    struct pipe_viewport_state vp;
    memset(&vp, 0, sizeof(vp));
    vp.scale[0] = 0.5f * (float)width;
    vp.scale[1] = -0.5f * (float)height;
    vp.scale[2] = 0.5f;
    vp.translate[0] = 0.5f * (float)width;
    vp.translate[1] = 0.5f * (float)height;
    vp.translate[2] = 0.5f;
    r->ctx->set_viewport_states(r->ctx, 0, 1, &vp);

    r->ctx->bind_rasterizer_state(r->ctx, r->rs_state);
    r->ctx->bind_blend_state(r->ctx, r->blend_state);
    r->ctx->bind_depth_stencil_alpha_state(r->ctx, r->dsa_state);
    r->ctx->bind_vs_state(r->ctx, r->vs);
    r->ctx->bind_fs_state(r->ctx, r->fs);
    if (r->ctx->bind_gs_state) {
        r->ctx->bind_gs_state(r->ctx, NULL);
    }
    if (r->ctx->bind_tcs_state) {
        r->ctx->bind_tcs_state(r->ctx, NULL);
    }
    if (r->ctx->bind_tes_state) {
        r->ctx->bind_tes_state(r->ctx, NULL);
    }
    r->ctx->bind_vertex_elements_state(r->ctx, r->velems);
    struct pipe_vertex_buffer vb;
    memset(&vb, 0, sizeof(vb));
    vb.buffer.resource = r->vbuf;
    r->ctx->set_vertex_buffers(r->ctx, 1, &vb);
    return r;
}

int oa_mesa_teapot_render(oa_mesa_teapot_t *r, float yaw_degrees,
                          unsigned char *rgba, unsigned long bytes) {
    if (!r || !r->ctx || !rgba) {
        return -22;
    }
    unsigned long need = (unsigned long)r->width * r->height * 4UL;
    if (bytes < need) {
        return -22;
    }
    const float deg2rad = 0.0174532925199433f;
    float yaw = yaw_degrees * deg2rad;
    float cy = cosf(yaw);
    float sy = sinf(yaw);
    /* Rotate the teapot from its z-up modeling space to y-up, tilt the top
     * slightly toward the camera, then apply the per-frame yaw. */
    const float ca = 0.2588190451f; /* cos(-75 deg) */
    const float sa = -0.9659258263f; /* sin(-75 deg) */
    float r00 = cy;
    float r01 = sy * sa;
    float r02 = sy * ca;
    float r10 = 0.0f;
    float r11 = ca;
    float r12 = -sa;
    float r20 = -sy;
    float r21 = cy * sa;
    float r22 = cy * ca;

    const float fovy = 3.171594802f; /* 1 / tan(35 deg / 2) */
    float aspect = (float)r->width / (float)r->height;
    float fx = fovy / aspect;
    float fy = fovy;
    const float near_z = 1.0f;
    const float far_z = 40.0f;
    const float dist = 8.5f;
    float pm22 = (far_z + near_z) / (near_z - far_z);
    float pm23 = (2.0f * far_z * near_z) / (near_z - far_z);
    float cm23 = pm23 - dist * pm22;

    float vs_const[28];
    vs_const[0] = fx * r00;
    vs_const[1] = fx * r01;
    vs_const[2] = fx * r02;
    vs_const[3] = 0.0f;
    vs_const[4] = fy * r10;
    vs_const[5] = fy * r11;
    vs_const[6] = fy * r12;
    vs_const[7] = 0.0f;
    vs_const[8] = pm22 * r20;
    vs_const[9] = pm22 * r21;
    vs_const[10] = pm22 * r22;
    vs_const[11] = cm23;
    vs_const[12] = -r20;
    vs_const[13] = -r21;
    vs_const[14] = -r22;
    vs_const[15] = dist;
    vs_const[16] = r00;
    vs_const[17] = r01;
    vs_const[18] = r02;
    vs_const[19] = 0.0f;
    vs_const[20] = r10;
    vs_const[21] = r11;
    vs_const[22] = r12;
    vs_const[23] = 0.0f;
    vs_const[24] = r20;
    vs_const[25] = r21;
    vs_const[26] = r22;
    vs_const[27] = 0.0f;

    float fs_const[20] = {
        0.50f, 0.70f, 0.50f, 0.0f,       /* light direction */
        0.86f, 0.48f, 0.20f, 1.0f,       /* diffuse/base color */
        1.00f, 0.86f, 0.62f, 1.0f,       /* specular color */
        0.18f, 0.75f, 0.0f, 0.0f,        /* ambient, specular strength */
        0.0f, 0.15f, 0.99f, 0.0f,        /* view direction */
    };

    struct pipe_constant_buffer vcb;
    memset(&vcb, 0, sizeof(vcb));
    vcb.user_buffer = vs_const;
    vcb.buffer_size = sizeof(vs_const);
    r->ctx->set_constant_buffer(r->ctx, MESA_SHADER_VERTEX, 0, &vcb);
    struct pipe_constant_buffer fcb;
    memset(&fcb, 0, sizeof(fcb));
    fcb.user_buffer = fs_const;
    fcb.buffer_size = sizeof(fs_const);
    r->ctx->set_constant_buffer(r->ctx, MESA_SHADER_FRAGMENT, 0, &fcb);

    union pipe_color_union clear_color;
    memset(&clear_color, 0, sizeof(clear_color));
    clear_color.f[0] = 0.045f;
    clear_color.f[1] = 0.060f;
    clear_color.f[2] = 0.100f;
    clear_color.f[3] = 1.0f;
    r->ctx->clear(r->ctx, PIPE_CLEAR_COLOR | PIPE_CLEAR_DEPTH, 0xf, 0, NULL,
                  &clear_color, 1.0, 0);

    struct pipe_draw_info info;
    memset(&info, 0, sizeof(info));
    info.mode = MESA_PRIM_TRIANGLES;
    info.instance_count = 1;
    struct pipe_draw_start_count_bias draw;
    memset(&draw, 0, sizeof(draw));
    draw.count = r->vertex_count;
    r->ctx->draw_vbo(r->ctx, &info, 0, NULL, &draw, 1);
    r->ctx->flush(r->ctx, NULL, 0);

    struct pipe_box box;
    memset(&box, 0, sizeof(box));
    box.width = r->width;
    box.height = r->height;
    box.depth = 1;
    struct pipe_transfer *transfer = NULL;
    const uint8_t *src = r->ctx->texture_map(
        r->ctx, r->color_tex, 0, PIPE_MAP_READ, &box, &transfer);
    if (!src || !transfer) {
        if (transfer) {
            r->ctx->texture_unmap(r->ctx, transfer);
        }
        return -1;
    }
    static int teapot_stride_logged;
    if (!teapot_stride_logged) {
        teapot_stride_logged = 1;
        oa_mesa_trace(1000 + (int)transfer->stride / 4);
    }
    unsigned long row_bytes = (unsigned long)r->width * 4UL;
    for (unsigned int row = 0; row < r->height; row++) {
        memcpy(rgba + row * row_bytes, src + row * transfer->stride,
               row_bytes);
    }
    r->ctx->texture_unmap(r->ctx, transfer);
    return 0;
}

void oa_mesa_teapot_destroy(oa_mesa_teapot_t *r) {
    if (!r) {
        return;
    }
    if (r->ctx) {
        struct pipe_framebuffer_state empty_fb;
        memset(&empty_fb, 0, sizeof(empty_fb));
        empty_fb.width = r->width;
        empty_fb.height = r->height;
        r->ctx->set_framebuffer_state(r->ctx, &empty_fb);
        if (r->dsa_state) {
            r->ctx->delete_depth_stencil_alpha_state(r->ctx, r->dsa_state);
        }
        if (r->blend_state) {
            r->ctx->delete_blend_state(r->ctx, r->blend_state);
        }
        if (r->rs_state) {
            r->ctx->delete_rasterizer_state(r->ctx, r->rs_state);
        }
        if (r->velems) {
            r->ctx->delete_vertex_elements_state(r->ctx, r->velems);
        }
        if (r->fs) {
            r->ctx->delete_fs_state(r->ctx, r->fs);
        }
        if (r->vs) {
            r->ctx->delete_vs_state(r->ctx, r->vs);
        }
        pipe_resource_reference(&r->vbuf, NULL);
        if (r->color_surf.texture) {
            pipe_resource_reference(&r->color_surf.texture, NULL);
        }
        if (r->depth_surf.texture) {
            pipe_resource_reference(&r->depth_surf.texture, NULL);
        }
        pipe_resource_reference(&r->color_tex, NULL);
        pipe_resource_reference(&r->depth_tex, NULL);
        r->ctx->destroy(r->ctx);
        r->ctx = NULL;
    }
    if (r->screen) {
        r->screen->destroy(r->screen);
        r->screen = NULL;
    }
    if (r->options_cache_ready) {
        driDestroyOptionCache(&r->option_cache);
    }
    if (r->options_info_ready) {
        driDestroyOptionInfo(&r->option_info);
    }
    if (r->fd >= 0) {
        (void)close(r->fd);
    }
    free(r);
}
