/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Minimal freestanding SHA-256 (FIPS 180-4).  Used by identity PIN hashing;
 * no libc allocation, no external crypto dependency.
 */

#ifndef OA_IDENTITY_SHA256_H
#define OA_IDENTITY_SHA256_H

#include <stdint.h>

#define OA_SHA256_DIGEST_BYTES 32

void oa_sha256(const unsigned char *data, unsigned long len,
               unsigned char out[OA_SHA256_DIGEST_BYTES]);

#endif
