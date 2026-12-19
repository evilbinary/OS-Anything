/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_CAMERA_SCCB_H
#define OA_CAMERA_SCCB_H

#include <stdint.h>

int SCCB_Init(int pin_sda, int pin_scl);
uint8_t SCCB_Probe(void);
uint8_t SCCB_Read(uint8_t slv_addr, uint8_t reg);
uint8_t SCCB_Write(uint8_t slv_addr, uint8_t reg, uint8_t data);

#endif /* OA_CAMERA_SCCB_H */
