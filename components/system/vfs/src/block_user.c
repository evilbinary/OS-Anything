/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * User-mode block library boundary.  A real block driver (virtio-blk user)
 * links this implementation; no capability lookup is used.
 */

#include "block.h"

int block_init(void) {
    return -1;
}

unsigned long long block_capacity(void) {
    return 0;
}

int block_read(unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    (void)lba;
    (void)count;
    (void)buf;
    return -1;
}

int block_write(unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    (void)lba;
    (void)count;
    (void)buf;
    return -1;
}

int block_flush(void) {
    return 0;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
