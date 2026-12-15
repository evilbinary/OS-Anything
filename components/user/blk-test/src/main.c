/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Block device multi-device test app.  Opens two devices backed by two
 * different block device processes, prints capacities and verifies writes.
 */

#include "block.h"
#include "mk.h"

static unsigned long line_text(char *buf, unsigned long pos,
                               const char *text) {
    while (*text && pos + 1 < 96) {
        buf[pos++] = *text++;
    }
    buf[pos] = 0;
    return pos;
}

static unsigned long line_num(char *buf, unsigned long pos,
                              unsigned long value) {
    char tmp[24];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos + 1 < 96) {
        buf[pos++] = tmp[--n];
    }
    buf[pos] = 0;
    return pos;
}

static void report_capacity(const char *name, unsigned long long capacity) {
    char line[96];
    unsigned long n = line_text(line, 0, "[blk-test] ");
    n = line_text(line, n, name);
    n = line_text(line, n, " capacity=");
    line_num(line, n, (unsigned long)capacity);
    mk_console_puts(line);
    mk_console_puts("\n");
}

static void report_ok(const char *name) {
    char line[96];
    unsigned long n = line_text(line, 0, "[blk-test] ");
    n = line_text(line, n, name);
    line_text(line, n, " ok");
    mk_console_puts(line);
    mk_console_puts("\n");
}

static void report_error(const char *name, const char *what) {
    char line[96];
    unsigned long n = line_text(line, 0, "[blk-test] ");
    n = line_text(line, n, name);
    n = line_text(line, n, " ");
    line_text(line, n, what);
    mk_console_puts(line);
    mk_console_puts("\n");
}

static int bytes_eq(const unsigned char *a, const unsigned char *b,
                    unsigned long n) {
    for (unsigned long i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int test_device(const char *name, const char *tag,
                       unsigned long long want_sectors) {
    block_dev_t *dev = block_open(name);
    if (!dev) {
        report_error(name, "open failed");
        return -1;
    }
    unsigned long long capacity = block_capacity(dev);
    report_capacity(name, capacity);
    if (want_sectors && capacity != want_sectors) {
        report_error(name, "capacity bad");
        block_close(dev);
        return -1;
    }
    unsigned char buf[512];
    unsigned char check[512];
    memset(buf, 0, sizeof(buf));
    unsigned long n = 0;
    while (tag[n] && n < sizeof(buf) - 1) {
        buf[n] = (unsigned char)tag[n];
        n++;
    }
    if (block_write(dev, 16, 1, buf) != 0) {
        report_error(name, "write failed");
        block_close(dev);
        return -1;
    }
    memset(check, 0, sizeof(check));
    if (block_read(dev, 16, 1, check) != 0 ||
        !bytes_eq(buf, check, sizeof(buf))) {
        report_error(name, "read failed");
        block_close(dev);
        return -1;
    }
    if (block_flush(dev) != 0) {
        report_error(name, "flush failed");
        block_close(dev);
        return -1;
    }
    report_ok(name);
    block_close(dev);
    return 0;
}

int main(void) {
    int rc = 0;
    rc |= test_device("raw0", "OA-RAW0", 4096);
    rc |= test_device("extra0", "OA-EXTRA0", 6144);
    mk_console_puts(rc == 0 ? "[blk-test] all ok\n" : "[blk-test] failed\n");
    mk_exit(rc == 0 ? 0 : 1);
    return 0;
}
