/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_MMU_EL2_H
#define OA_MMU_EL2_H

int mmu_el2_init(unsigned long ram_base, unsigned long guest_base,
                 unsigned long guest_size);
int mmu_el2_enable(void);

#endif
