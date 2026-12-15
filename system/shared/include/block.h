/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * block.v1 public device-handle ABI.
 *
 * Consumers open a logical device by its profile name and use the handle for
 * all I/O.  The binding behind the handle (direct driver, block device
 * process, kernel or sim) is invisible to the consumer.
 */

#ifndef OA_BLOCK_H
#define OA_BLOCK_H

#define BLOCK_SECTOR_SIZE 512UL

typedef struct block_dev block_dev_t;

block_dev_t *block_open(const char *name);
int block_close(block_dev_t *dev);
unsigned long long block_capacity(block_dev_t *dev);
int block_read(block_dev_t *dev, unsigned long long lba, unsigned int count,
               unsigned char *buf);
int block_write(block_dev_t *dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf);
int block_flush(block_dev_t *dev);

#endif /* OA_BLOCK_H */
