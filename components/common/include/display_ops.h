/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Internal display driver ops adapter.  This is a C-level implementation
 * detail, not a public YAML interface.
 */

#ifndef OA_DISPLAY_OPS_H
#define OA_DISPLAY_OPS_H

#include "display.h"

typedef struct oa_display_ops {
    int (*init)(int instance);
    int (*info)(int instance, display_info_t *out);
    int (*set_mode)(int instance, unsigned int width, unsigned int height,
                    unsigned int bpp);
    int (*fill)(int instance, unsigned int rgb888);
    int (*fill_rect)(int instance, unsigned int x, unsigned int y,
                     unsigned int width, unsigned int height,
                     unsigned int rgb888);
    int (*flush)(int instance);
    int (*flush_rect)(int instance, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height);
} oa_display_ops_t;

#endif /* OA_DISPLAY_OPS_H */
