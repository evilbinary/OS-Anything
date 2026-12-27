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
    unsigned int stride;
    unsigned char pixel[4];
} oa_mesa_offscreen_result_t;

int oa_mesa_offscreen_clear(oa_mesa_offscreen_result_t *out,
                            void (*progress)(int));

#ifdef __cplusplus
}
#endif

#endif
