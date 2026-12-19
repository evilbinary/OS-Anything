/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * SCCB adapter for OV2640 on top of the generic i2c.v1 driver.
 */

#include "sccb.h"

#include "i2c.h"

#define SCCB_BUS 0U
#define SCCB_ADDR 0x30U

int SCCB_Init(int pin_sda, int pin_scl) {
    return i2c_init(SCCB_BUS, (unsigned int)pin_sda, (unsigned int)pin_scl);
}

uint8_t SCCB_Probe(void) {
    unsigned char reg = 0;
    return i2c_write(SCCB_BUS, SCCB_ADDR, &reg, 1) == 0 ? SCCB_ADDR : 0;
}

uint8_t SCCB_Read(uint8_t slv_addr, uint8_t reg) {
    unsigned char value = 0xff;
    if (i2c_read_reg(SCCB_BUS, slv_addr, reg, &value, 1) != 0) {
        return 0xff;
    }
    return value;
}

uint8_t SCCB_Write(uint8_t slv_addr, uint8_t reg, uint8_t data) {
    if (i2c_write_reg(SCCB_BUS, slv_addr, reg, &data, 1) != 0) {
        return 0xff;
    }
    return 0;
}
