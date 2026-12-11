/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#ifndef OA_OAFS_H
#define OA_OAFS_H

int oafs_init(void);
long oafs_load(void *buf, unsigned long len);
int oafs_save(const void *buf, unsigned long len);
unsigned long oafs_capacity(void);

#endif
