/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 */

#ifndef OA_DEV_MD5_H
#define OA_DEV_MD5_H

typedef struct {
    unsigned int state[4];
    unsigned long long count;
    unsigned char buf[64];
} dev_md5_t;

void dev_md5_init(dev_md5_t *ctx);
void dev_md5_update(dev_md5_t *ctx, const void *data, unsigned long len);
void dev_md5_final(dev_md5_t *ctx, unsigned char out[16]);
void dev_md5_hex(const unsigned char digest[16], char out[33]);

#endif /* OA_DEV_MD5_H */
