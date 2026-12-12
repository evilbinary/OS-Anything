/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Freestanding C string/memory subset shared by kernel and firmware code.
 * No malloc, no stdio and no architecture-specific code.
 */

#ifndef OA_LIBC_STRING_H
#define OA_LIBC_STRING_H

typedef unsigned long oa_size_t;

void *memcpy(void *dst, const void *src, oa_size_t n);
void *memmove(void *dst, const void *src, oa_size_t n);
void *memset(void *dst, int c, oa_size_t n);
int memcmp(const void *a, const void *b, oa_size_t n);

oa_size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, oa_size_t n);
char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, oa_size_t n);
char *strchr(const char *s, int c);

#endif
