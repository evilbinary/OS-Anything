/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_BLOCK_H
#define OA_BLOCK_H

int block_init(void);
unsigned long long block_capacity(void);
int block_read(unsigned long long lba, unsigned int count, unsigned char *buf);
int block_write(unsigned long long lba, unsigned int count, const unsigned char *buf);
int block_flush(void);

#endif
