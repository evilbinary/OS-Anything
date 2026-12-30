/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * libpng user-library identity marker.  The libpng 1.6.37 objects are built
 * by ya.py/ymake into .cache/thirdparty/libpng/osa-libs/libpng.a and linked
 * into applications that include this library in build.user_libs.
 */

const char *oa_libpng_version(void) {
    return "1.6.37";
}
