/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host/EL0 file, directory, and process helpers used by the ewokos-desktop
 * port and by the upstream libdui theme loader after patching its
 * EwokOS vfs_readfile path.
 */

#ifndef OA_DESK_COMPAT_H
#define OA_DESK_COMPAT_H

#include <stddef.h>

typedef struct desk_dirent {
    int type;
    unsigned long size;
    char name[40];
} desk_dirent_t;

/* Read a whole text file into a malloc'ed NUL-terminated buffer.  Sets *len
 * to the byte count and returns NULL when the file cannot be read. */
char *desk_read_text_file(const char *path, int *len);

/* Replace a small text file through the filesystem (settings/theme writes). */
int desk_write_text_file(const char *path, const char *text, unsigned long len);

/* List a directory (skips ".", ".."); returns entry count or negative error. */
int desk_list_dir(const char *path, desk_dirent_t *out, int max);

/* Process/clock helpers abstracted so host tests can link the shell. */
long desk_ps(char *buf, unsigned long len);
long desk_clock_ms(void);
long desk_kill(long pid);

/* Host tests can override DUI_THEME_DIR; EL0 targets have no environment and
 * read the deployed /etc/desk filesystem tree. */
const char *desk_getenv(const char *name);

#endif /* OA_DESK_COMPAT_H */
