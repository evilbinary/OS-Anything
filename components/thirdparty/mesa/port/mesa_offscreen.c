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
#include "oa_mesa.h"

#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/driconf.h"
#include "util/macros.h"
#include "util/xmlconfig.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

static const driOptionDescription oa_dri_options[] = {
#include "gallium/drivers/freedreno/driinfo_freedreno.h"
};

#define OA_TEST_SIZE 4

int oa_mesa_offscreen_clear(oa_mesa_offscreen_result_t *out,
                            void (*progress)(int)) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->fd = -1;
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
