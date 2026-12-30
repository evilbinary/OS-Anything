/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * libudev user-library identity marker.  The upstream objects are
 * built by libudev/ya.py through ymake into a static archive.
 */

const char *oa_udev_version(void) {
    return "1.0.4";
}
