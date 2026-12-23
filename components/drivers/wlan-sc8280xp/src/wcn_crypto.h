/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal self-contained WPA2 crypto primitives (SHA-1, HMAC-SHA1,
 * PBKDF2-HMAC-SHA1 and AES-128-CBC decrypt) used by the WCN6855 supplicant.
 * This replaces the EwokOS reference's mbedTLS/wolfCrypt adapter.
 */

#ifndef OA_WCN_CRYPTO_H
#define OA_WCN_CRYPTO_H

#include <stdint.h>

#define INVALID_DEVID (-1)
#define WC_SHA 1
#define AES_DECRYPTION 0

typedef struct {
    uint32_t h[5];
    uint64_t total;
    uint8_t buf[64];
    unsigned int buf_len;
} wcn_sha1_ctx;

typedef struct {
    wcn_sha1_ctx inner;
    wcn_sha1_ctx outer;
    int active;
} Hmac;

typedef struct {
    uint32_t rk[44];
    uint8_t iv[16];
    int active;
} Aes;

int wc_HmacInit(Hmac *h, void *heap, int dev_id);
int wc_HmacSetKey(Hmac *h, int type, const uint8_t *key, unsigned length);
int wc_HmacUpdate(Hmac *h, const uint8_t *data, unsigned length);
int wc_HmacFinal(Hmac *h, uint8_t out[20]);
void wc_HmacFree(Hmac *h);

int wc_AesInit(Aes *aes, void *heap, int dev_id);
int wc_AesSetKey(Aes *aes, const uint8_t *key, unsigned length,
                 const uint8_t iv[16], int direction);
int wc_AesSetIV(Aes *aes, const uint8_t iv[16]);
int wc_AesCbcDecrypt(Aes *aes, uint8_t *out, const uint8_t *in,
                     unsigned length);
void wc_AesFree(Aes *aes);

int wc_PBKDF2(uint8_t *out, const uint8_t *password, int password_length,
              const uint8_t *salt, int salt_length, int iterations,
              int output_length, int hash_type);

#endif /* OA_WCN_CRYPTO_H */
