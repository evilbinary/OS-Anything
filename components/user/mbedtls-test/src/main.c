/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <mbedtls/gcm.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <string.h>

int main(void) {
    oa_puts("[mbedtls-test] start\n");
    char line[128];

    int version_ok = strcmp(MBEDTLS_VERSION_STRING, "3.6.8") == 0;
    oa_snprintf(line, sizeof(line), "[mbedtls-test] version %s\n",
                version_ok ? MBEDTLS_VERSION_STRING : "fail");
    oa_puts(line);

    static const unsigned char sha_expected[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    unsigned char digest[32];
    memset(digest, 0, sizeof(digest));
    int sha_ok = mbedtls_sha256((const unsigned char *)"abc", 3, digest, 0) == 0 &&
                 memcmp(digest, sha_expected, sizeof(digest)) == 0;
    oa_snprintf(line, sizeof(line), "[mbedtls-test] sha256 %s\n",
                sha_ok ? "ok" : "fail");
    oa_puts(line);

    static const unsigned char key[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    };
    static const unsigned char iv[12] = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b,
    };
    const unsigned char plain[] = "hello mbedtls gcm";
    unsigned char cipher[32];
    unsigned char decoded[32];
    unsigned char tag[16];
    int gcm_ok = 0;
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    if (mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128) == 0 &&
        mbedtls_gcm_crypt_and_tag(
            &gcm, MBEDTLS_GCM_ENCRYPT, sizeof(plain) - 1, iv, sizeof(iv),
            NULL, 0, plain, cipher, sizeof(tag), tag) == 0 &&
        mbedtls_gcm_auth_decrypt(
            &gcm, sizeof(plain) - 1, iv, sizeof(iv), NULL, 0, tag,
            sizeof(tag), cipher, decoded) == 0 &&
        memcmp(decoded, plain, sizeof(plain) - 1) == 0) {
        gcm_ok = 1;
    }
    mbedtls_gcm_free(&gcm);
    oa_snprintf(line, sizeof(line), "[mbedtls-test] aes-gcm %s\n",
                gcm_ok ? "ok" : "fail");
    oa_puts(line);

    int all = version_ok && sha_ok && gcm_ok;
    oa_puts(all ? "[mbedtls-test] ok\n" : "[mbedtls-test] fail\n");
    return all ? 0 : 1;
}
