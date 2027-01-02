/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_CONSOLE_H
#define OA_CONSOLE_H

int console_init(void);
int console_init_with_base(unsigned long base, unsigned int clock);
void console_putc(char c);
void console_puts(const char *s);
void console_putdec(unsigned long value);
void console_puthex(unsigned long value);

#endif
