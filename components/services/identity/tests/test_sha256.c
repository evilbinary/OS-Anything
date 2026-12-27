/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host test vectors for the identity SHA-256 helper.
 */

#include <stdio.h>
#include <string.h>

#include "sha256.h"

static int failures;

static void check_hex(const char *message, const char *want_hex) {
    unsigned char digest[OA_SHA256_DIGEST_BYTES];
    oa_sha256((const unsigned char *)message, (unsigned long)strlen(message),
              digest);
    char got[OA_SHA256_DIGEST_BYTES * 2 + 1];
    const char *hex = "0123456789abcdef";
    for (int i = 0; i < OA_SHA256_DIGEST_BYTES; i++) {
        got[i * 2] = hex[(digest[i] >> 4) & 0x0f];
        got[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    got[sizeof(got) - 1] = 0;
    if (strcmp(got, want_hex) != 0) {
        printf("FAIL sha256 len=%lu got=%s want=%s\n",
               (unsigned long)strlen(message), got, want_hex);
        failures++;
    }
}

int main(void) {
    check_hex("", "e3b0c44298fc1c149afbf4c8996fb924"
                 "27ae41e4649b934ca495991b7852b855");
    check_hex("abc", "ba7816bf8f01cfea414140de5dae222"
                    "3b00361a396177a9cb410ff61f20015ad");
    check_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
              "248d6a61d20638b8e5c026930c3e6039"
              "a33ce45964ff2167f6ecedd419db06c1");

    char block[65];
    memset(block, 'a', 64);
    block[64] = 0;
    check_hex(block, "ffe054fe7ae0cb6dc65c3af9b61d5209"
                     "f439851db43d0ba5997337df154668eb");

    char long_input[1001];
    memset(long_input, 'x', 1000);
    long_input[1000] = 0;
    check_hex(long_input, "44f8354494a5ba03ba1792a8d3e9c534"
                         "c47a9181980fde7a3f44b06ef2ae7c7f");
    if (failures) {
        printf("sha256 tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("sha256 tests: all passed\n");
    return 0;
}
