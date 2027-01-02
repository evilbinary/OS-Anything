/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_BOOT_FDT_H
#define OA_BOOT_FDT_H

int boot_fdt_patch(void *dtb, unsigned long mem_base, unsigned long mem_size);
int boot_fdt_log_chosen(void *dtb);

#endif
