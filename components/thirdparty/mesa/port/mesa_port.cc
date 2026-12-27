/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Mesa user-library identity marker.  The actual Mesa objects are built by
 * scripts/build.py into .cache/thirdparty/mesa/osa-libs/liboa_mesa.a and
 * linked into applications that use this library.
 */

extern "C" const char *oa_mesa_version(void) {
    return "26.2.6";
}
