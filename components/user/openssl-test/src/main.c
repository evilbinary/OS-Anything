/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/opensslv.h>
#include <string.h>

int main(void) {
    oa_puts("[openssl-test] start\n");
    char line[160];

    const char *version = OpenSSL_version(OPENSSL_VERSION);
    int version_ok = version != NULL &&
                     strstr(version, "OpenSSL 3.5.9") == version;
    oa_snprintf(line, sizeof(line), "[openssl-test] version %s\n",
                version_ok ? "3.5.9" : "fail");
    oa_puts(line);

    static const unsigned char sha_expected[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    unsigned char digest[32];
    unsigned int digest_len = 0;
    memset(digest, 0, sizeof(digest));
    int sha_ok = EVP_Digest("abc", 3, digest, &digest_len, EVP_sha256(),
                            NULL) == 1 &&
                 digest_len == sizeof(digest) &&
                 memcmp(digest, sha_expected, sizeof(digest)) == 0;
    oa_snprintf(line, sizeof(line), "[openssl-test] sha256 %s\n",
                sha_ok ? "ok" : "fail");
    oa_puts(line);

    static const unsigned char key[32] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    };
    static const unsigned char iv[12] = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b,
    };
    static const unsigned char plain[] = "hello openssl gcm";
    unsigned char cipher[48];
    unsigned char decoded[48];
    unsigned char tag[16];
    int cipher_len = 0;
    int decoded_len = 0;
    int out_len = 0;
    int gcm_ok = 0;
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (ctx != NULL &&
        EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, sizeof(iv), NULL) == 1 &&
        EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv) == 1 &&
        EVP_EncryptUpdate(ctx, cipher, &out_len, plain,
                          (int)sizeof(plain) - 1) == 1) {
        cipher_len = out_len;
        if (EVP_EncryptFinal_ex(ctx, cipher + cipher_len, &out_len) == 1) {
            cipher_len += out_len;
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, sizeof(tag),
                                    tag) == 1) {
                EVP_CIPHER_CTX_free(ctx);
                ctx = EVP_CIPHER_CTX_new();
                if (ctx != NULL &&
                    EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL,
                                       NULL) == 1 &&
                    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN,
                                        sizeof(iv), NULL) == 1 &&
                    EVP_DecryptInit_ex(ctx, NULL, NULL, key, iv) == 1 &&
                    EVP_DecryptUpdate(ctx, decoded, &decoded_len, cipher,
                                      cipher_len) == 1 &&
                    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG,
                                        sizeof(tag), tag) == 1 &&
                    EVP_DecryptFinal_ex(ctx, decoded + decoded_len,
                                        &out_len) == 1) {
                    decoded_len += out_len;
                    gcm_ok = decoded_len == (int)sizeof(plain) - 1 &&
                             memcmp(decoded, plain, sizeof(plain) - 1) == 0;
                }
            }
        }
    }
    if (ctx != NULL) {
        EVP_CIPHER_CTX_free(ctx);
    }
    oa_snprintf(line, sizeof(line), "[openssl-test] aes-gcm %s\n",
                gcm_ok ? "ok" : "fail");
    oa_puts(line);

    int all = version_ok && sha_ok && gcm_ok;
    oa_puts(all ? "[openssl-test] ok\n" : "[openssl-test] fail\n");
    return all ? 0 : 1;
}
