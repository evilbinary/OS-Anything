/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_OAFS_H
#define OA_OAFS_H

#include "block.h"

int oafs_init(block_dev_t *dev);
long oafs_load(void *buf, unsigned long len);
int oafs_save(const void *buf, unsigned long len);
unsigned long oafs_capacity(void);

#endif
