/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Block driver adapter contract and generated binding glue declarations.
 * This is an internal C contract, not a second public YAML interface id.
 */

#ifndef OA_BLOCK_DRIVER_H
#define OA_BLOCK_DRIVER_H

#include "block.h"

typedef struct block_driver_ops {
    int (*init)(int instance);
    unsigned long long (*capacity)(int instance);
    int (*read)(int instance, unsigned long long lba, unsigned int count,
                unsigned char *buf);
    int (*write)(int instance, unsigned long long lba, unsigned int count,
                 const unsigned char *buf);
    int (*flush)(int instance);
} block_driver_ops_t;

/* One logical block device hosted by a block device process. */
typedef struct {
    unsigned int device_id;
    const char *name;
    const block_driver_ops_t *ops;
    int instance;
} oa_block_service_device_t;

/* Generated per-app glue; fallback definitions live in block.c/block_service.c. */
int oa_block_direct_lookup(const char *name, const block_driver_ops_t **ops,
                           int *instance);
int oa_block_service_device_count(void);
const oa_block_service_device_t *oa_block_service_device_at(int index);

static inline int oa_block_streq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

#endif /* OA_BLOCK_DRIVER_H */
