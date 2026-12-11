/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_LOADER_H
#define OA_LOADER_H

typedef struct {
    unsigned long entry;
    unsigned long base;
    unsigned long size;
    int segments;
} oa_loaded_image_t;

int loader_probe(const void *image, unsigned long size);
int loader_load(const void *image, unsigned long size, oa_loaded_image_t *out);

#endif
