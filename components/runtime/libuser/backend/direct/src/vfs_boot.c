/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Lazy VFS bootstrap for the direct/unikernel backend.  The image links
 * services/vfs, so fs.v1 and oa_* share one ramfs instance.
 */

#include "direct_vfs.h"
#include "vfs.h"

static int g_vfs_ready;

int direct_vfs_ensure(void) {
    if (g_vfs_ready) {
        return 0;
    }
    if (vfs_init() != 0) {
        return -1;
    }
    g_vfs_ready = 1;
    return 0;
}
