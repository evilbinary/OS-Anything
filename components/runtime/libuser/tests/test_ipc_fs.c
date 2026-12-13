/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Host tests for libuser IPC fs wire.  mk/fs transport is replaced by stubs.
 */

#include <stdio.h>

#include "fs.h"
#include "fs_ipc.h"
#include "libuser.h"
#include "mk.h"

#include <string.h>

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static int g_ep;
static mk_msg_t g_msg;
static int g_calls;
static int g_service_opens;

int oa_service_open(const char *name, int min_version, unsigned int rights,
                    oa_iface_t *out) {
    (void)name;
    (void)min_version;
    (void)rights;
    g_service_opens++;
    memset(out, 0, sizeof(*out));
    out->ops = (const void *)0x1234;
    out->ctx = (void *)7;
    return 0;
}

long mk_ipc_call(int ep, mk_msg_t *msg) {
    g_ep = ep;
    g_msg = *msg;
    g_calls++;
    msg->code = 0;
    if (msg->label == FS_IPC_OP_OPEN) {
        msg->words[0] = 3;
    } else if (msg->label == FS_IPC_OP_READ) {
        unsigned long want = msg->words[1];
        if (want > 4) {
            want = 4;
        }
        msg->words[0] = want;
        const char *data = "abcd";
        memcpy(&msg->words[1], data, want);
    } else if (msg->label == FS_IPC_OP_WRITE) {
        msg->words[0] = msg->words[1];
    }
    return 0;
}

static void test_open_path(void) {
    g_calls = 0;
    g_service_opens = 0;
    long fd = fs_open("/hello.txt", 0);
    CHECK(fd == 3);
    CHECK(g_ep == 7);
    CHECK(g_service_opens == 1);
    CHECK(g_calls == 1);
    CHECK(g_msg.label == FS_IPC_OP_OPEN);
    CHECK(g_msg.words[0] == 0);

    const char *path = (const char *)&g_msg.words[1];
    CHECK(strcmp(path, "/hello.txt") == 0);

    /* cached endpoint: no second capability request */
    fd = fs_open("/hello.txt", 0);
    CHECK(fd == 3);
    CHECK(g_service_opens == 1);
}

static void test_read_write(void) {
    char buf[8];
    memset(buf, 0, sizeof(buf));
    long n = fs_read(3, buf, 4);
    CHECK(n == 4);
    CHECK(strcmp(buf, "abcd") == 0);
    CHECK(g_msg.label == FS_IPC_OP_READ);
    CHECK(g_msg.words[0] == 3);
    CHECK(g_msg.words[1] == 4);

    n = fs_write(3, "xyz", 3);
    CHECK(n == 3);
    CHECK(g_msg.label == FS_IPC_OP_WRITE);
    CHECK(g_msg.words[0] == 3);
    CHECK(g_msg.words[1] == 3);
    CHECK(strcmp((const char *)&g_msg.words[2], "xyz") == 0);
}

int main(void) {
    test_open_path();
    test_read_write();
    if (failures) {
        printf("libuser ipc fs tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("libuser ipc fs tests: ok\n");
    return 0;
}
