/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Reserved placeholder for the monolithic POSIX syscall personality.
 * The real implementation will register POSIX handlers on mono.syscall.v1.
 */

int mono_posix_init(void) {
    return -95; /* -ENOTSUP: not implemented yet */
}
