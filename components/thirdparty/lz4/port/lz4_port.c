/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * lz4 user-library identity marker.  The upstream objects are
 * built by lz4/ya.py through ymake into a static archive.
 */

const char *oa_lz4_version(void) {
    return "1.8.3";
}
