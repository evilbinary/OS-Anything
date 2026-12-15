/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * block.v1 public handle ABI.
 *
 * Consumers open a logical block device by its profile instance name and use
 * the returned process-local handle id for all I/O.  The binding behind the
 * handle (direct driver, block service process, kernel or sim) is invisible
 * to the consumer.
 */

#ifndef OA_BLOCK_H
#define OA_BLOCK_H

#define OA_BLOCK_SECTOR_SIZE 512UL

int block_open(const char *name);
int block_close(int dev);
unsigned long long block_capacity(int dev);
int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf);
int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf);
int block_flush(int dev);

#endif /* OA_BLOCK_H */
