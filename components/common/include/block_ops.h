/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * Internal block driver ops adapter.  This is a C-level implementation detail,
 * not a public YAML interface.
 */

#ifndef OA_BLOCK_OPS_H
#define OA_BLOCK_OPS_H

#include "block.h"

typedef struct oa_block_ops {
    int (*init)(int instance);
    unsigned long long (*capacity)(int instance);
    int (*read)(int instance, unsigned long long lba,
                unsigned int count, unsigned char *buf);
    int (*write)(int instance, unsigned long long lba,
                 unsigned int count, const unsigned char *buf);
    int (*flush)(int instance);
} oa_block_ops_t;

#endif /* OA_BLOCK_OPS_H */
