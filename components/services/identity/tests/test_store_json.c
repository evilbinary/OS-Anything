/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for compact /system/users.json format/parse helpers.
 */

#include <stdio.h>
#include <string.h>

#include "identity.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void fill_hex(char *dst, unsigned long len, char c) {
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = c;
    }
    dst[len] = 0;
}

static void make_users(oa_user_t users[2]) {
    memset(users, 0, sizeof(oa_user_t) * 2);
    users[0].uid = 1000;
    snprintf(users[0].name, sizeof(users[0].name), "yui");
    snprintf(users[0].display, sizeof(users[0].display), "YUI \"User\"");
    users[0].role = OA_ROLE_ADMIN;
    users[0].auto_login = 1;
    users[0].disabled = 0;
    snprintf(users[0].avatar, sizeof(users[0].avatar), "#89b4fa");
    fill_hex(users[0].pin_salt, OA_IDENTITY_SALT_HEX, 'a');
    fill_hex(users[0].pin_hash, OA_IDENTITY_HASH_HEX, 'b');
    users[0].pin_iters = 1000;

    users[1].uid = 1001;
    snprintf(users[1].name, sizeof(users[1].name), "alice");
    snprintf(users[1].display, sizeof(users[1].display), "Alice");
    users[1].role = OA_ROLE_STANDARD;
    users[1].auto_login = 0;
    users[1].disabled = 1;
    snprintf(users[1].avatar, sizeof(users[1].avatar), "#f5e0dc");
    fill_hex(users[1].pin_salt, OA_IDENTITY_SALT_HEX, 'c');
    fill_hex(users[1].pin_hash, OA_IDENTITY_HASH_HEX, 'd');
    users[1].pin_iters = 2000;
}

int main(void) {
    oa_user_t users[2];
    make_users(users);
    char buf[1024];
    unsigned long len = 0;
    CHECK(identity_store_format(users, 2, 1002, buf, sizeof(buf), &len) ==
          OA_AUTH_OK);
    CHECK(len > 0 && len < sizeof(buf));
    CHECK(strstr(buf, "\"version\":1") != NULL);
    CHECK(strstr(buf, "\"next_uid\":1002") != NULL);
    CHECK(strstr(buf, "\"name\":\"yui\"") != NULL);
    CHECK(strstr(buf, "\"display\":\"YUI \\\"User\\\"\"") != NULL);
    CHECK(strstr(buf, "\"role\":\"admin\"") != NULL);
    CHECK(strstr(buf, "\"auto_login\":true") != NULL);
    CHECK(strstr(buf, "\"disabled\":true") != NULL);
    CHECK(strstr(buf, "\"pin_iters\":2000") != NULL);
    /* Plaintext PINs are never part of the schema/data. */
    CHECK(strstr(buf, "1234") == NULL);
    CHECK(strstr(buf, "2468") == NULL);

    oa_user_t parsed[2];
    memset(parsed, 0, sizeof(parsed));
    uint32_t next = 0;
    int count = 0;
    CHECK(identity_store_parse(buf, len, parsed, 2, &next, &count) ==
          OA_AUTH_OK);
    CHECK(count == 2);
    CHECK(next == 1002);
    CHECK(parsed[0].uid == 1000);
    CHECK(strcmp(parsed[0].name, "yui") == 0);
    CHECK(strcmp(parsed[0].display, "YUI \"User\"") == 0);
    CHECK(parsed[0].role == OA_ROLE_ADMIN);
    CHECK(parsed[0].auto_login == 1);
    CHECK(parsed[0].disabled == 0);
    CHECK(strcmp(parsed[0].avatar, "#89b4fa") == 0);
    CHECK(strcmp(parsed[0].pin_salt, users[0].pin_salt) == 0);
    CHECK(strcmp(parsed[0].pin_hash, users[0].pin_hash) == 0);
    CHECK(parsed[0].pin_iters == 1000);
    CHECK(parsed[1].uid == 1001);
    CHECK(parsed[1].role == OA_ROLE_STANDARD);
    CHECK(parsed[1].disabled == 1);
    CHECK(parsed[1].pin_iters == 2000);

    /* Re-formatting parsed data produces an equal document. */
    char buf2[1024];
    unsigned long len2 = 0;
    CHECK(identity_store_format(parsed, count, next, buf2, sizeof(buf2),
                                &len2) == OA_AUTH_OK);
    CHECK(len2 == len && memcmp(buf, buf2, len) == 0);

    /* Buffer sizing and invalid inputs. */
    CHECK(identity_store_format(users, 2, 1002, buf, 64, &len) ==
          OA_AUTH_ENOSPC);
    CHECK(identity_store_format(0, 1, 1002, buf, sizeof(buf), &len) ==
          OA_AUTH_EINVAL);
    CHECK(identity_store_format(users, 2, 1002, 0, sizeof(buf), &len) ==
          OA_AUTH_EINVAL);
    CHECK(identity_store_format(users, -1, 1002, buf, sizeof(buf), &len) ==
          OA_AUTH_EINVAL);
    CHECK(identity_store_parse(buf, 0, parsed, 2, &next, &count) < 0);
    CHECK(identity_store_parse(0, 10, parsed, 2, &next, &count) < 0);
    static const char empty_doc[] = "{\"version\":1,\"users\":[]}";
    CHECK(identity_store_parse(empty_doc, (unsigned long)strlen(empty_doc),
                               parsed, 2, &next, &count) == OA_AUTH_OK);
    CHECK(count == 0 && next == OA_UID_USER_MIN);

    /* Capacity overflow and malformed/duplicate records fail closed. */
    CHECK(identity_store_parse(buf, len, parsed, 1, &next, &count) ==
          OA_AUTH_ENOSPC);
    oa_user_t users_full[2];
    make_users(users_full);
    CHECK(identity_store_format(users_full, 2, 1002, buf, sizeof(buf),
                                &len) == OA_AUTH_OK);
    static const char bad_version[] = "{\"version\":2,\"users\":[]}";
    static const char missing_version[] = "{\"users\":[]}";
    static const char bad_role[] =
        "{\"version\":1,\"users\":[{\"uid\":1000,"
        "\"name\":\"x\",\"role\":\"bad\","
        "\"pin_salt\":\"aaaaaaaaaaaaaaaa\","
        "\"pin_hash\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbb\""
        ",\"pin_iters\":1}]}";
    static const char bad_salt[] =
        "{\"version\":1,\"users\":[{\"uid\":1000,"
        "\"name\":\"x\",\"role\":\"standard\","
        "\"pin_salt\":\"short\","
        "\"pin_hash\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbb\""
        ",\"pin_iters\":1}]}";
    CHECK(identity_store_parse(bad_version,
                               (unsigned long)strlen(bad_version),
                               parsed, 2, &next, &count) < 0);
    CHECK(identity_store_parse(missing_version,
                               (unsigned long)strlen(missing_version),
                               parsed, 2, &next, &count) < 0);
    CHECK(identity_store_parse(bad_role, (unsigned long)strlen(bad_role),
                               parsed, 2, &next, &count) < 0);
    CHECK(identity_store_parse(bad_salt, (unsigned long)strlen(bad_salt),
                               parsed, 2, &next, &count) < 0);

    if (failures) {
        printf("identity store tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("identity store tests: all passed\n");
    return 0;
}
