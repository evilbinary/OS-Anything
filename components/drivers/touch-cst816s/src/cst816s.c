/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 CST816S touch controller driver using open-drain GPIO bit-bang
 * I2C (100-400 kHz, polling).
 */

#include "cst816s.h"

#define GPIO_BASE 0x60004000UL
#define IO_MUX_BASE 0x60009000UL

#define GPIO_OUT_W1TS 0x08U
#define GPIO_OUT_W1TC 0x0CU
#define GPIO_ENABLE_W1TS 0x24U
#define GPIO_PIN0 0x74U
#define GPIO_IN 0x3CU

#define GPIO_PAD_DRIVER_OD (1U << 2)
#define GPIO_PIN_CFG(pin) (GPIO_PIN0 + (unsigned int)(pin) * 4U)
#define IO_MUX_CFG(pin) (0x04U + (unsigned int)(pin) * 4U)
#define IO_MUX_FUN_IE (1U << 9)
#define IO_MUX_FUN_PU (1U << 8)
#define IO_MUX_FUN_PD (1U << 7)
#define IO_MUX_MCU_SEL_GPIO (1U << 12)

#define CST816S_MAX_GPIO 10

static cst816s_config_t s_cfg;
static int s_ready;

static void reg_wr(unsigned long addr, unsigned int value) {
    *(volatile unsigned int *)addr = value;
}

static unsigned int reg_rd(unsigned long addr) {
    return *(volatile unsigned int *)addr;
}

static void i2c_delay(void) {
    for (volatile int i = 0; i < 32; i++) {
    }
}

static void pin_high(int pin) {
    reg_wr(GPIO_BASE + GPIO_OUT_W1TS, 1U << (unsigned int)pin);
}

static void pin_low(int pin) {
    reg_wr(GPIO_BASE + GPIO_OUT_W1TC, 1U << (unsigned int)pin);
}

static int pin_read(int pin) {
    return (int)((reg_rd(GPIO_BASE + GPIO_IN) >> (unsigned int)pin) & 1U);
}

static void i2c_pin_init(int pin) {
    unsigned long mux = IO_MUX_BASE + IO_MUX_CFG(pin);
    unsigned int value = reg_rd(mux);
    value &= ~(7U << 12);
    value |= IO_MUX_MCU_SEL_GPIO;
    value |= IO_MUX_FUN_IE | IO_MUX_FUN_PU;
    value &= ~IO_MUX_FUN_PD;
    reg_wr(mux, value);

    unsigned long pin_cfg = GPIO_BASE + GPIO_PIN_CFG(pin);
    reg_wr(pin_cfg, reg_rd(pin_cfg) | GPIO_PAD_DRIVER_OD);
    reg_wr(GPIO_BASE + GPIO_ENABLE_W1TS, 1U << (unsigned int)pin);
    pin_high(pin);
}

static int pin_ok(int pin) {
    return pin >= 0 && pin <= CST816S_MAX_GPIO;
}

static void sda_high(void) {
    pin_high(s_cfg.sda);
}

static void sda_low(void) {
    pin_low(s_cfg.sda);
}

static int sda_read(void) {
    return pin_read(s_cfg.sda);
}

static void scl_high(void) {
    pin_high(s_cfg.scl);
}

static void scl_low(void) {
    pin_low(s_cfg.scl);
}

static int i2c_start(void) {
    sda_high();
    scl_high();
    i2c_delay();
    if (!sda_read()) {
        return -1;
    }
    sda_low();
    i2c_delay();
    scl_low();
    i2c_delay();
    return 0;
}

static void i2c_stop(void) {
    sda_low();
    i2c_delay();
    scl_high();
    i2c_delay();
    sda_high();
    i2c_delay();
}

static int i2c_write_byte(uint8_t byte) {
    for (int bit = 7; bit >= 0; bit--) {
        if ((byte >> bit) & 1U) {
            sda_high();
        } else {
            sda_low();
        }
        i2c_delay();
        scl_high();
        i2c_delay();
        scl_low();
        i2c_delay();
    }
    sda_high();
    i2c_delay();
    scl_high();
    i2c_delay();
    int ack = sda_read() == 0;
    scl_low();
    i2c_delay();
    return ack ? 0 : -1;
}

static uint8_t i2c_read_byte(int ack) {
    uint8_t byte = 0;
    sda_high();
    for (int bit = 7; bit >= 0; bit--) {
        i2c_delay();
        scl_high();
        i2c_delay();
        if (sda_read()) {
            byte |= (uint8_t)(1U << bit);
        }
        scl_low();
        i2c_delay();
    }
    if (ack) {
        sda_low();
    } else {
        sda_high();
    }
    i2c_delay();
    scl_high();
    i2c_delay();
    scl_low();
    sda_high();
    i2c_delay();
    return byte;
}

int cst816s_init(const cst816s_config_t *cfg) {
    s_ready = 0;
    if (!cfg || !pin_ok(cfg->sda) || !pin_ok(cfg->scl) ||
        cfg->sda == cfg->scl || cfg->addr == 0) {
        return -22;
    }
    s_cfg = *cfg;
    i2c_pin_init(s_cfg.sda);
    i2c_pin_init(s_cfg.scl);
    s_ready = 1;
    return 0;
}

int cst816s_read(uint16_t *x, uint16_t *y, int *pressed) {
    if (!s_ready || !pressed) {
        return -1;
    }
    uint8_t write_addr = (uint8_t)(s_cfg.addr << 1);
    uint8_t read_addr = (uint8_t)(write_addr | 1U);
    uint8_t reg = 0x02;
    uint8_t buf[5] = {0};

    if (i2c_start() != 0) {
        return -1;
    }
    if (i2c_write_byte(write_addr) != 0 || i2c_write_byte(reg) != 0) {
        i2c_stop();
        return -1;
    }
    if (i2c_start() != 0) {
        return -1;
    }
    if (i2c_write_byte(read_addr) != 0) {
        i2c_stop();
        return -1;
    }
    for (int i = 0; i < 5; i++) {
        buf[i] = i2c_read_byte(i < 4);
    }
    i2c_stop();

    *pressed = buf[0] != 0;
    if (x) {
        *x = (uint16_t)(((buf[1] & 0x0FU) << 8) | buf[2]);
    }
    if (y) {
        *y = (uint16_t)(((buf[3] & 0x0FU) << 8) | buf[4]);
    }
    return 0;
}
