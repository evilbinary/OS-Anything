/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 */

#ifndef OA_RP1_H
#define OA_RP1_H

int rp1_init(void);
unsigned long long rp1_periph_base(void);
unsigned long long rp1_sram_base(void);
unsigned int rp1_msix_vectors(void);
int rp1_msix_enable(unsigned int vector, unsigned long long msg_addr,
                    unsigned int data);
int rp1_msix_disable(unsigned int vector);
int rp1_msix_ack(unsigned int vector);
unsigned int rp1_irq_number(unsigned int vector);

#endif
