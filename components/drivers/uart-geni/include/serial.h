/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 */

#ifndef OA_SERIAL_H
#define OA_SERIAL_H

int serial_init_with_base(unsigned long base, unsigned long clock);
int serial_init(void);
void serial_putc(char c);
void serial_write(const char *s, unsigned long len);
void serial_puts(const char *s);
void serial_putu(unsigned long long v);
void serial_puthex(unsigned long long v);
int serial_rx_irq_enable(void);
int serial_rx_irq_disable(void);
int serial_getc(void);
int serial_has_input(void);

#endif /* OA_SERIAL_H */
