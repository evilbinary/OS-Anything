/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_USERCOPY_H
#define OA_USERCOPY_H

int user_range_ok(const void *ptr, unsigned long len);
int copy_from_user(void *dst, const void *src, unsigned long len);
int copy_to_user(void *dst, const void *src, unsigned long len);

#endif
