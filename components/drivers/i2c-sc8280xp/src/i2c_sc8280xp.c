/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP open-drain GPIO bit-banged I2C master implementing i2c.v1 on
 * top of gpio.v1.
 */

#include "i2c.h"
#include "gpio.h"
#include "runtime.h"

#include <stdint.h>

#define I2C_SC8280XP_MAX_BUS 4u
#define I2C_SC8280XP_MAX_PIN 255u
#define I2C_XFER_US 100000u
#define I2C_STRETCH_US 25000u
#define I2C_HALF_US 3u

#define I2C_LINE_SDA 0u
#define I2C_LINE_SCL 1u

#define I2C_RC_OK 0
#define I2C_RC_ERR 1
#define I2C_RC_NACK 2

typedef struct {
    unsigned int sda;
    unsigned int scl;
    int ready;
} i2c_bus_t;

static i2c_bus_t g_bus[I2C_SC8280XP_MAX_BUS];

static inline uint64_t i2c_counter(void) {
    uint64_t value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline uint64_t i2c_counter_freq(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static uint64_t i2c_now_us(void) {
    uint64_t freq = i2c_counter_freq();
    if (freq) {
        return (i2c_counter() * 1000000ULL) / freq;
    }
    long ms = rt_monotonic_ms();
    return ms > 0 ? (uint64_t)ms * 1000ULL : 0;
}

static void i2c_delay_us(uint32_t us) {
    if (!us) {
        return;
    }
    if (us >= 1000u) {
        (void)rt_sleep_ticks((unsigned long)((us + 999u) / 1000u));
        return;
    }
    uint64_t freq = i2c_counter_freq();
    if (!freq) {
        return;
    }
    uint64_t ticks = (freq * (uint64_t)us) / 1000000ULL;
    if (!ticks) {
        ticks = 1;
    }
    uint64_t start = i2c_counter();
    while (i2c_counter() - start < ticks) {
        __asm__ volatile("nop");
    }
}

static unsigned int i2c_pin(const i2c_bus_t *bus, unsigned int line) {
    return line == I2C_LINE_SCL ? bus->scl : bus->sda;
}

static void i2c_line_release(const i2c_bus_t *bus, unsigned int line) {
    unsigned int pin = i2c_pin(bus, line);
    gpio_config(0, pin, GPIO_FUNC_INPUT);
    gpio_pull(0, pin, GPIO_PULL_UP);
}

static void i2c_line_low(const i2c_bus_t *bus, unsigned int line) {
    unsigned int pin = i2c_pin(bus, line);
    gpio_output(0, pin, 0);
    gpio_config(0, pin, GPIO_FUNC_OUTPUT);
}

static int i2c_line_level(const i2c_bus_t *bus, unsigned int line) {
    return gpio_input(0, i2c_pin(bus, line)) != 0u;
}

static void i2c_delay(void) { i2c_delay_us(I2C_HALF_US); }

static int i2c_clock_high(const i2c_bus_t *bus, uint64_t deadline) {
    uint64_t start = i2c_now_us();
    i2c_line_release(bus, I2C_LINE_SCL);
    for (unsigned int i = 0; i < 10000u; i++) {
        uint64_t now = i2c_now_us();
        if (now >= deadline || now - start >= I2C_STRETCH_US) {
            return -1;
        }
        if (i2c_line_level(bus, I2C_LINE_SCL)) {
            return 0;
        }
        i2c_delay();
    }
    return -1;
}

static int i2c_start(const i2c_bus_t *bus, uint64_t deadline, int repeated) {
    i2c_line_release(bus, I2C_LINE_SDA);
    i2c_delay();
    if (i2c_clock_high(bus, deadline)) {
        return -1;
    }
    i2c_delay();
    if (!repeated && !i2c_line_level(bus, I2C_LINE_SDA)) {
        return I2C_RC_ERR;
    }
    i2c_line_low(bus, I2C_LINE_SDA);
    i2c_delay();
    i2c_line_low(bus, I2C_LINE_SCL);
    return 0;
}

static int i2c_stop(const i2c_bus_t *bus) {
    i2c_line_low(bus, I2C_LINE_SCL);
    i2c_line_low(bus, I2C_LINE_SDA);
    i2c_delay();
    int rc = i2c_clock_high(bus, i2c_now_us() + I2C_STRETCH_US);
    i2c_delay();
    i2c_line_release(bus, I2C_LINE_SDA);
    i2c_delay();
    i2c_line_release(bus, I2C_LINE_SCL);
    return rc;
}

static int i2c_put_bit(const i2c_bus_t *bus, int value, uint64_t deadline) {
    if (value) {
        i2c_line_release(bus, I2C_LINE_SDA);
    } else {
        i2c_line_low(bus, I2C_LINE_SDA);
    }
    i2c_delay();
    if (i2c_clock_high(bus, deadline)) {
        return -1;
    }
    i2c_delay();
    i2c_line_low(bus, I2C_LINE_SCL);
    return 0;
}

static int i2c_get_bit(const i2c_bus_t *bus, uint64_t deadline) {
    i2c_line_release(bus, I2C_LINE_SDA);
    i2c_delay();
    if (i2c_clock_high(bus, deadline)) {
        return -1;
    }
    i2c_delay();
    int value = i2c_line_level(bus, I2C_LINE_SDA);
    i2c_line_low(bus, I2C_LINE_SCL);
    return value;
}

static int i2c_put_byte(const i2c_bus_t *bus, uint8_t value,
                        uint64_t deadline) {
    for (unsigned int i = 0; i < 8u; i++) {
        if (i2c_put_bit(bus, !!(value & (0x80u >> i)), deadline)) {
            return -1;
        }
    }
    int ack = i2c_get_bit(bus, deadline);
    if (ack < 0) {
        return -1;
    }
    return ack == 0 ? 0 : I2C_RC_NACK;
}

static int i2c_get_byte(const i2c_bus_t *bus, uint8_t *out, int last,
                        uint64_t deadline) {
    uint8_t value = 0;
    for (unsigned int i = 0; i < 8u; i++) {
        int bit = i2c_get_bit(bus, deadline);
        if (bit < 0) {
            return -1;
        }
        value = (uint8_t)((value << 1) | (unsigned int)bit);
    }
    if (i2c_put_bit(bus, last ? 1 : 0, deadline)) {
        return -1;
    }
    *out = value;
    return 0;
}

static int i2c_normalize(int rc) {
    if (rc == 0) {
        return 0;
    }
    return rc == I2C_RC_NACK ? -5 : -16;
}

static const i2c_bus_t *i2c_bus_get(unsigned int bus) {
    if (bus >= I2C_SC8280XP_MAX_BUS || !g_bus[bus].ready) {
        return 0;
    }
    return &g_bus[bus];
}

static int i2c_transfer_raw(const i2c_bus_t *bus, uint8_t addr,
                            const uint8_t *tx, unsigned int tx_len,
                            uint8_t *rx, unsigned int rx_len) {
    uint64_t deadline = i2c_now_us() + I2C_XFER_US;
    int rc = i2c_start(bus, deadline, 0);
    if (rc) {
        i2c_line_release(bus, I2C_LINE_SDA);
        i2c_line_release(bus, I2C_LINE_SCL);
        return rc;
    }
    rc = i2c_put_byte(bus, (uint8_t)(addr << 1), deadline);
    if (rc) {
        goto out;
    }
    for (unsigned int i = 0; i < tx_len; i++) {
        rc = i2c_put_byte(bus, tx[i], deadline);
        if (rc) {
            goto out;
        }
    }
    if (!rx_len) {
        rc = 0;
        goto out;
    }
    rc = i2c_start(bus, deadline, 1);
    if (rc) {
        goto out;
    }
    rc = i2c_put_byte(bus, (uint8_t)((addr << 1) | 1u), deadline);
    if (rc) {
        goto out;
    }
    for (unsigned int i = 0; i < rx_len; i++) {
        rc = i2c_get_byte(bus, &rx[i], i + 1u == rx_len, deadline);
        if (rc) {
            goto out;
        }
    }
    rc = 0;
out:
    if (i2c_stop(bus)) {
        rc = -1;
    }
    return rc;
}

int i2c_init(unsigned int bus, unsigned int sda, unsigned int scl) {
    if (bus >= I2C_SC8280XP_MAX_BUS || sda > I2C_SC8280XP_MAX_PIN ||
        scl > I2C_SC8280XP_MAX_PIN || sda == scl) {
        return -22;
    }
    i2c_bus_t *b = &g_bus[bus];
    b->sda = sda;
    b->scl = scl;
    b->ready = 1;
    i2c_line_release(b, I2C_LINE_SDA);
    i2c_line_release(b, I2C_LINE_SCL);
    return 0;
}

int i2c_transfer(unsigned int bus, unsigned int addr, const unsigned char *tx,
                 unsigned int tx_len, unsigned char *rx,
                 unsigned int rx_len) {
    const i2c_bus_t *b = i2c_bus_get(bus);
    if (!b || addr > 0x7fu || (!tx && tx_len) || (!rx && rx_len)) {
        return -22;
    }
    return i2c_normalize(
        i2c_transfer_raw(b, (uint8_t)addr, tx, tx_len, rx, rx_len));
}

int i2c_write(unsigned int bus, unsigned int addr, const unsigned char *data,
              unsigned int len) {
    const i2c_bus_t *b = i2c_bus_get(bus);
    if (!b || addr > 0x7fu || (!data && len)) {
        return -22;
    }
    return i2c_normalize(
        i2c_transfer_raw(b, (uint8_t)addr, data, len, 0, 0));
}

int i2c_read(unsigned int bus, unsigned int addr, unsigned char *data,
             unsigned int len) {
    const i2c_bus_t *b = i2c_bus_get(bus);
    if (!b || addr > 0x7fu || (!data && len)) {
        return -22;
    }
    return i2c_normalize(
        i2c_transfer_raw(b, (uint8_t)addr, 0, 0, data, len));
}

int i2c_write_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                  const unsigned char *data, unsigned int len) {
    const i2c_bus_t *b = i2c_bus_get(bus);
    if (!b || addr > 0x7fu || (!data && len)) {
        return -22;
    }
    uint64_t deadline = i2c_now_us() + I2C_XFER_US;
    int rc = i2c_start(b, deadline, 0);
    if (rc) {
        i2c_line_release(b, I2C_LINE_SDA);
        i2c_line_release(b, I2C_LINE_SCL);
        return i2c_normalize(rc);
    }
    rc = i2c_put_byte(b, (uint8_t)(addr << 1), deadline);
    if (!rc) {
        rc = i2c_put_byte(b, reg, deadline);
    }
    for (unsigned int i = 0; !rc && i < len; i++) {
        rc = i2c_put_byte(b, data[i], deadline);
    }
    if (i2c_stop(b)) {
        rc = -1;
    }
    return i2c_normalize(rc);
}

int i2c_read_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                 unsigned char *data, unsigned int len) {
    const i2c_bus_t *b = i2c_bus_get(bus);
    if (!b || addr > 0x7fu || (!data && len)) {
        return -22;
    }
    uint8_t reg_buf = reg;
    return i2c_transfer(bus, addr, &reg_buf, 1, data, len);
}
