/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 */

#include "block.h"
#include "mk.h"

static unsigned char g_sector[512] __attribute__((aligned(16)));

static void append_text(char *buf, unsigned long *pos, const char *text) {
    while (*text && *pos + 1 < 64) {
        buf[(*pos)++] = *text++;
    }
    buf[*pos] = 0;
}

static void append_num(char *buf, unsigned long *pos, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && *pos + 1 < 64) {
        buf[(*pos)++] = tmp[--n];
    }
    buf[*pos] = 0;
}

static void log_capacity(const char *name, int dev) {
    unsigned long long capacity = block_capacity(dev);
    char line[64];
    unsigned long pos = 0;
    append_text(line, &pos, "[blk-test] ");
    append_text(line, &pos, name);
    append_text(line, &pos, " capacity=");
    append_num(line, &pos, (unsigned long)capacity);
    append_text(line, &pos, "\n");
    mk_console_puts(line);
}

static int bytes_match(const unsigned char *buf, const char *magic,
                       unsigned long n) {
    for (unsigned long i = 0; i < n; i++) {
        if (buf[i] != (unsigned char)magic[i]) {
            return 0;
        }
    }
    return 1;
}

int main(void) {
    int data0 = block_open("data0");
    int raw0 = block_open("raw0");
    int extra0 = block_open("extra0");
    int missing = block_open("missing");
    mk_console_puts(missing < 0 ? "[blk-test] missing rejected\n"
                                : "[blk-test] missing accepted\n");
    if (data0 < 0 || raw0 < 0 || extra0 < 0) {
        mk_console_puts("[blk-test] open failed\n");
        mk_exit(1);
        return 1;
    }
    log_capacity("data0", data0);
    log_capacity("raw0", raw0);
    log_capacity("extra0", extra0);

    if (block_read(data0, 2048, 1, g_sector) == 0 &&
        bytes_match(g_sector, "OAFS2", 5)) {
        mk_console_puts("[blk-test] data0 super ok\n");
    } else {
        mk_console_puts("[blk-test] data0 super bad\n");
    }

    if (block_read(extra0, 16384, 1, g_sector) == 0 &&
        bytes_match(g_sector + 82, "FAT32   ", 8)) {
        mk_console_puts("[blk-test] extra0 boot ok\n");
    } else {
        mk_console_puts("[blk-test] extra0 boot bad\n");
    }

    for (int i = 0; i < 512; i++) {
        g_sector[i] = (unsigned char)(i ^ 0x5a);
    }
    int raw_ok = block_write(raw0, 100, 1, g_sector) == 0;
    for (int i = 0; i < 512; i++) {
        g_sector[i] = 0;
    }
    raw_ok = raw_ok && block_read(raw0, 100, 1, g_sector) == 0;
    for (int i = 0; raw_ok && i < 512; i++) {
        if (g_sector[i] != (unsigned char)(i ^ 0x5a)) {
            raw_ok = 0;
        }
    }
    raw_ok = raw_ok && block_flush(raw0) == 0;
    mk_console_puts(raw_ok ? "[blk-test] raw0 rw ok\n"
                           : "[blk-test] raw0 rw bad\n");

    int handles_ok = block_close(data0) == 0 && block_close(raw0) == 0 &&
                     block_close(extra0) == 0 &&
                     block_close(raw0) < 0;
    mk_console_puts(handles_ok ? "[blk-test] handles ok\n"
                               : "[blk-test] handles bad\n");
    mk_console_puts("[blk-test] done\n");
    mk_exit(0);
    return 0;
}
