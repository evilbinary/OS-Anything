/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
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

/* Host-sim diagnostics used by the kernel workload verifier. */
void serial_sim_capture_reset(void);
const char *serial_sim_capture_buffer(void);
unsigned long serial_sim_capture_len(void);

#endif
