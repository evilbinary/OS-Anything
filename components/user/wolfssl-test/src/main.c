/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#define WOLFSSL_USER_SETTINGS
#include <wolfssl/version.h>
#include <wolfssl/wolfcrypt/aes.h>
#include <wolfssl/wolfcrypt/hash.h>
#include <string.h>

int main(void) {
    oa_puts("[wolfssl-test] start\n");
    char line[128];

    int version_ok = strcmp(LIBWOLFSSL_VERSION_STRING, "5.9.6") == 0;
    oa_snprintf(line, sizeof(line), "[wolfssl-test] version %s\n",
                version_ok ? LIBWOLFSSL_VERSION_STRING : "fail");
    oa_puts(line);

    static const byte sha_expected[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    byte digest[32];
    memset(digest, 0, sizeof(digest));
    int sha_ok = wc_Sha256Hash((const byte *)"abc", 3, digest) == 0 &&
                 memcmp(digest, sha_expected, sizeof(digest)) == 0;
    oa_snprintf(line, sizeof(line), "[wolfssl-test] sha256 %s\n",
                sha_ok ? "ok" : "fail");
    oa_puts(line);

    static const byte key[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    };
    static const byte iv[12] = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b,
    };
    const byte plain[] = "hello wolfssl gcm";
    byte cipher[32];
    byte decoded[32];
    byte tag[16];
    int gcm_ok = 0;
    Aes aes;
    memset(&aes, 0, sizeof(aes));
    if (wc_AesInit(&aes, NULL, INVALID_DEVID) == 0 &&
        wc_AesGcmSetKey(&aes, key, sizeof(key)) == 0 &&
        wc_AesGcmEncrypt(&aes, cipher, plain, (word32)sizeof(plain) - 1,
                         iv, sizeof(iv), tag, sizeof(tag), NULL, 0) == 0 &&
        wc_AesGcmDecrypt(&aes, decoded, cipher, (word32)sizeof(plain) - 1,
                         iv, sizeof(iv), tag, sizeof(tag), NULL, 0) == 0 &&
        memcmp(decoded, plain, sizeof(plain) - 1) == 0) {
        gcm_ok = 1;
    }
    wc_AesFree(&aes);
    oa_snprintf(line, sizeof(line), "[wolfssl-test] aes-gcm %s\n",
                gcm_ok ? "ok" : "fail");
    oa_puts(line);

    int all = version_ok && sha_ok && gcm_ok;
    oa_puts(all ? "[wolfssl-test] ok\n" : "[wolfssl-test] fail\n");
    return all ? 0 : 1;
}
