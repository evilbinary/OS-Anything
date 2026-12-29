/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Classic ESP32 bit-banged I2C master implementing i2c.v1 on top of gpio.v1.
 * Lines are open-drain: driving low switches the pin to output 0, releasing
 * switches it back to input with pull-up.
 */

#include <stdint.h>

#include "i2c.h"

#include "gpio.h"

#define I2C_BUS_MAX 1

static int s_sda[I2C_BUS_MAX];
static int s_scl[I2C_BUS_MAX];
static int s_ready[I2C_BUS_MAX];

static void i2c_delay(void) {
    /* ~3.3 us at 240 MHz / ~10 us at 80 MHz: safe for SCCB. */
    uint32_t start;
    __asm__ volatile("rsr %0, ccount" : "=r"(start));
    for (;;) {
        uint32_t now;
        __asm__ volatile("rsr %0, ccount" : "=r"(now));
        if ((uint32_t)(now - start) >= 800U) {
            break;
        }
    }
}

static void line_low(int pin) {
    gpio_output(0, (unsigned int)pin, 0);
    gpio_config(0, (unsigned int)pin, GPIO_FUNC_OUTPUT);
}

static void line_release(int pin) {
    gpio_config(0, (unsigned int)pin, GPIO_FUNC_INPUT);
}

static int line_read(int pin) {
    return (int)gpio_input(0, (unsigned int)pin);
}

static int bus_ok(unsigned int bus) {
    return bus < I2C_BUS_MAX && s_ready[bus];
}

static int i2c_start(unsigned int bus) {
    int sda = s_sda[bus];
    int scl = s_scl[bus];
    line_release(sda);
    line_release(scl);
    i2c_delay();
    if (!line_read(sda)) {
        return -1;
    }
    line_low(sda);
    i2c_delay();
    line_low(scl);
    i2c_delay();
    return 0;
}

static void i2c_stop(unsigned int bus) {
    int sda = s_sda[bus];
    int scl = s_scl[bus];
    line_low(scl);
    line_low(sda);
    i2c_delay();
    line_release(scl);
    i2c_delay();
    line_release(sda);
    i2c_delay();
}

static int i2c_write_byte(unsigned int bus, unsigned char value) {
    int sda = s_sda[bus];
    int scl = s_scl[bus];
    for (int bit = 7; bit >= 0; bit--) {
        if ((value >> bit) & 1U) {
            line_release(sda);
        } else {
            line_low(sda);
        }
        i2c_delay();
        line_release(scl);
        i2c_delay();
        line_low(scl);
        i2c_delay();
    }
    line_release(sda);
    i2c_delay();
    line_release(scl);
    i2c_delay();
    int ack = line_read(sda) == 0;
    line_low(scl);
    i2c_delay();
    return ack ? 0 : -1;
}

static unsigned char i2c_read_byte(unsigned int bus, int ack) {
    int sda = s_sda[bus];
    int scl = s_scl[bus];
    unsigned char value = 0;
    line_release(sda);
    for (int bit = 7; bit >= 0; bit--) {
        i2c_delay();
        line_release(scl);
        i2c_delay();
        if (line_read(sda)) {
            value |= (unsigned char)(1U << bit);
        }
        line_low(scl);
        i2c_delay();
    }
    if (ack) {
        line_low(sda);
    } else {
        line_release(sda);
    }
    i2c_delay();
    line_release(scl);
    i2c_delay();
    line_low(scl);
    line_release(sda);
    i2c_delay();
    return value;
}

static int i2c_write_reg_bytes(unsigned int bus, unsigned int addr,
                               unsigned char reg, const unsigned char *data,
                               unsigned int len) {
    if (!bus_ok(bus) || addr > 0x7fU || (!data && len > 0)) {
        return -22;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)(addr << 1)) != 0 ||
        i2c_write_byte(bus, reg) != 0) {
        i2c_stop(bus);
        return -5;
    }
    for (unsigned int i = 0; i < len; i++) {
        if (i2c_write_byte(bus, data[i]) != 0) {
            i2c_stop(bus);
            return -5;
        }
    }
    i2c_stop(bus);
    return 0;
}

int i2c_init(unsigned int bus, unsigned int sda, unsigned int scl) {
    if (bus >= I2C_BUS_MAX || sda > 39U || scl > 39U || sda == scl) {
        return -22;
    }
    s_sda[bus] = (int)sda;
    s_scl[bus] = (int)scl;
    gpio_output(0, sda, 0);
    gpio_output(0, scl, 0);
    gpio_config(0, sda, GPIO_FUNC_INPUT);
    gpio_config(0, scl, GPIO_FUNC_INPUT);
    gpio_pull(0, sda, GPIO_PULL_UP);
    gpio_pull(0, scl, GPIO_PULL_UP);
    s_ready[bus] = 1;
    return 0;
}

int i2c_write(unsigned int bus, unsigned int addr,
              const unsigned char *data, unsigned int len) {
    if (!bus_ok(bus) || addr > 0x7fU || (!data && len > 0)) {
        return -22;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)(addr << 1)) != 0) {
        i2c_stop(bus);
        return -5;
    }
    for (unsigned int i = 0; i < len; i++) {
        if (i2c_write_byte(bus, data[i]) != 0) {
            i2c_stop(bus);
            return -5;
        }
    }
    i2c_stop(bus);
    return 0;
}

int i2c_read(unsigned int bus, unsigned int addr,
             unsigned char *data, unsigned int len) {
    if (!bus_ok(bus) || addr > 0x7fU || (!data && len > 0)) {
        return -22;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)((addr << 1) | 1U)) != 0) {
        i2c_stop(bus);
        return -5;
    }
    for (unsigned int i = 0; i < len; i++) {
        data[i] = i2c_read_byte(bus, i + 1U < len);
    }
    i2c_stop(bus);
    return 0;
}

int i2c_write_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                  const unsigned char *data, unsigned int len) {
    return i2c_write_reg_bytes(bus, addr, reg, data, len);
}

int i2c_read_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                 unsigned char *data, unsigned int len) {
    if (!bus_ok(bus) || addr > 0x7fU || (!data && len > 0)) {
        return -22;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)(addr << 1)) != 0 ||
        i2c_write_byte(bus, reg) != 0) {
        i2c_stop(bus);
        return -5;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)((addr << 1) | 1U)) != 0) {
        i2c_stop(bus);
        return -5;
    }
    for (unsigned int i = 0; i < len; i++) {
        data[i] = i2c_read_byte(bus, i + 1U < len);
    }
    i2c_stop(bus);
    return 0;
}

int i2c_transfer(unsigned int bus, unsigned int addr, const unsigned char *tx,
                 unsigned int tx_len, unsigned char *rx,
                 unsigned int rx_len) {
    if (!bus_ok(bus) || addr > 0x7fU || (!tx && tx_len > 0) ||
        (!rx && rx_len > 0)) {
        return -22;
    }
    if (i2c_start(bus) != 0) {
        return -16;
    }
    if (i2c_write_byte(bus, (unsigned char)(addr << 1)) != 0) {
        i2c_stop(bus);
        return -5;
    }
    for (unsigned int i = 0; i < tx_len; i++) {
        if (i2c_write_byte(bus, tx[i]) != 0) {
            i2c_stop(bus);
            return -5;
        }
    }
    if (rx_len > 0) {
        if (i2c_start(bus) != 0) {
            i2c_stop(bus);
            return -16;
        }
        if (i2c_write_byte(bus, (unsigned char)((addr << 1) | 1U)) != 0) {
            i2c_stop(bus);
            return -5;
        }
        for (unsigned int i = 0; i < rx_len; i++) {
            rx[i] = i2c_read_byte(bus, i + 1U < rx_len);
        }
    }
    i2c_stop(bus);
    return 0;
}
