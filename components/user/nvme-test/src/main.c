/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * NVMe block.v1 smoke test.  Opens the nvme0 namespace exposed by the nvme
 * block service, reports its capacity and reads the first 512-byte sector.
 */

#include "block.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

#include <string.h>

static unsigned char g_sector[OA_BLOCK_SECTOR_SIZE];

static void test_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write_async(text, strlen(text));
    }
}

int main(void) {
    char line[256];
    int ok = 1;
    int dev = block_open("nvme0");
    unsigned long long capacity = 0;
    if (dev < 0) {
        ok = 0;
    } else {
        capacity = block_capacity(dev);
        if (capacity == 0) {
            ok = 0;
        }
    }
    memset(g_sector, 0, sizeof(g_sector));
    int read_rc = -1;
    if (ok) {
        read_rc = block_read(dev, 0, 1, g_sector);
        if (read_rc != 0) {
            ok = 0;
        }
    }
    unsigned int sig = 0;
    if (ok) {
        sig = (unsigned int)g_sector[510] | ((unsigned int)g_sector[511] << 8);
    }
    oa_snprintf(line, sizeof(line),
                "[nvme-test] %s dev=%d capacity=%llu read=%d sig=%04x "
                "first=%02x%02x%02x%02x\n",
                ok ? "ok" : "failed", dev, capacity, read_rc, sig,
                g_sector[0], g_sector[1], g_sector[2], g_sector[3]);
    test_log(line);
    long fd = fs_open("/fat/NVME_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_write(fd, "\n", 1);
        (void)fs_close(fd);
    }
    if (dev >= 0) {
        (void)block_close(dev);
    }
    return ok ? 0 : 1;
}
