/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <crypt.h>
#include <string.h>

int main(void) {
    oa_puts("[libxcrypt-test] start\n");
    char line[160];

    int version_ok = XCRYPT_VERSION_MAJOR == 4 && XCRYPT_VERSION_MINOR == 5 &&
                     strcmp(XCRYPT_VERSION_STR, "4.5.2") == 0;
    oa_snprintf(line, sizeof(line), "[libxcrypt-test] version %s\n",
                version_ok ? XCRYPT_VERSION_STR : "fail");
    oa_puts(line);

    char setting[CRYPT_GENSALT_OUTPUT_SIZE];
    static const char entropy[] = "0123456789abcdef";
    char *salt = crypt_gensalt_rn("$6$", 0, entropy, (int)sizeof(entropy) - 1,
                                  setting, (int)sizeof(setting));
    int gensalt_ok = salt != NULL && strncmp(salt, "$6$", 3) == 0;
    oa_snprintf(line, sizeof(line), "[libxcrypt-test] gensalt %s\n",
                gensalt_ok ? "$6$" : "fail");
    oa_puts(line);

    char hash[CRYPT_OUTPUT_SIZE];
    hash[0] = '\0';
    int crypt_ok = 0;
    if (gensalt_ok) {
        char *h = crypt("password", salt);
        if (h != NULL && strncmp(h, "$6$", 3) == 0) {
            size_t n = strlen(h);
            if (n < sizeof(hash)) {
                memcpy(hash, h, n + 1);
                char *same = crypt("password", hash);
                int same_ok = same != NULL && strcmp(same, hash) == 0;
                char *wrong = crypt("wrong-password", hash);
                crypt_ok = same_ok && wrong != NULL &&
                           strcmp(wrong, hash) != 0;
            }
        }
    }
    oa_snprintf(line, sizeof(line), "[libxcrypt-test] crypt %s\n",
                crypt_ok ? "ok" : "fail");
    oa_puts(line);

    int all = version_ok && gensalt_ok && crypt_ok;
    oa_puts(all ? "[libxcrypt-test] ok\n" : "[libxcrypt-test] fail\n");
    return all ? 0 : 1;
}
