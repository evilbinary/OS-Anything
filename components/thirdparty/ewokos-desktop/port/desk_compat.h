/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host/EL0 file and environment helpers used by the upstream EwokOS desktop
 * libdui theme loader after patching its EwokOS vfs_readfile path.
 */

#ifndef OA_DESK_COMPAT_H
#define OA_DESK_COMPAT_H

/* Read a whole text file into a malloc'ed NUL-terminated buffer.  Sets *len
 * to the byte count and returns NULL when the file cannot be read. */
char *desk_read_text_file(const char *path, int *len);

/* Host tests can override DUI_THEME_DIR; EL0 targets have no environment and
 * fall back to the compiled-in theme defaults. */
const char *desk_getenv(const char *name);

#endif /* OA_DESK_COMPAT_H */
