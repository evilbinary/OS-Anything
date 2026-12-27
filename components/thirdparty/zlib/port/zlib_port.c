/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * zlib user-library identity marker.  The zlib 1.2.12 objects are compiled
 * directly from the pinned third-party source tree.
 */

#include "zlib.h"

const char *oa_zlib_version(void) {
    return ZLIB_VERSION;
}
