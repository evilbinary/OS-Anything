/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#ifndef OA_UART_H
#define OA_UART_H

void uart_init(void);
void uart_putc(char c);
void uart_puts(const char *s);
void uart_putu(unsigned long long v);

#endif
