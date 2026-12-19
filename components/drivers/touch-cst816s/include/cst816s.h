/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_CST816S_H
#define OA_CST816S_H

#include <stdint.h>

typedef struct cst816s_config {
    int sda;
    int scl;
    uint8_t addr; /* 7-bit address, default 0x15 */
} cst816s_config_t;

int cst816s_init(const cst816s_config_t *cfg);
/* Returns 0 on I2C success, negative on bus error. */
int cst816s_read(uint16_t *x, uint16_t *y, int *pressed);

#endif /* OA_CST816S_H */
