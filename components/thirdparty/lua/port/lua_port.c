/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * lua user-library identity marker.  The upstream objects are
 * built by lua/ya.py through ymake into a static archive.
 */

const char *oa_lua_version(void) {
    return "5.4.3";
}
