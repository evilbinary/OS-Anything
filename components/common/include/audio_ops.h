/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal audio.v1 driver ops adapter (direct binding).
 */

#ifndef OA_AUDIO_OPS_H
#define OA_AUDIO_OPS_H

#include "audio.h"

typedef struct oa_audio_ops {
    int (*init)(void);
    int (*poll)(void);
    int (*write)(const void *pcm, unsigned int bytes);
    int (*set_volume)(unsigned int percent);
    int (*drain)(void);
    int (*stop)(void);
    int (*get_status)(audio_status_t *out);
} oa_audio_ops_t;

#endif /* OA_AUDIO_OPS_H */
