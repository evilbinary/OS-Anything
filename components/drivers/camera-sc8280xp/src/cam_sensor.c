/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Open-drain I2C on SC8280XP CCI2 bus1 (GPIO12 SDA, GPIO13 SCL) and the
 * HI846 sensor configuration.
 */

#include "cam_internal.h"
#include "hi846_regs.h"

#include <string.h>

#define I2C_SDA_PIN 12u
#define I2C_SCL_PIN 13u
#define I2C_XFER_NS 100000000ULL
#define I2C_STRETCH_NS 25000000ULL
#define I2C_HALF_US 3u
#define I2C_OK 0
#define I2C_ERR 1
#define I2C_NACK 2

static int g_i2c_last_status;
static int g_i2c_opened;
static uint32_t g_chip_id = 0xffffffffu;

/* Use a counter for sub-millisecond bit timing. */
static inline uint64_t cnt_val(void) {
    uint64_t value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline uint64_t cnt_frq(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static inline uint64_t us_now(void) {
    uint64_t freq = cnt_frq();
    if (freq) {
        return (cnt_val() * 1000000ULL) / freq;
    }
    return cam_now_ms() * 1000ULL;
}

static void i2c_line(unsigned pin, int released) {
    if (released) {
        cam_gpio_release(pin, 1);
    } else {
        cam_gpio_release(pin, 0);
    }
}

static void i2c_delay(void) {
    cam_delay_us(I2C_HALF_US);
}

static int i2c_clock_high(uint64_t deadline) {
    uint64_t start = us_now();
    i2c_line(I2C_SCL_PIN, 1);
    for (unsigned i = 0; i < 10000u; i++) {
        uint64_t now = us_now();
        if (now >= deadline || now - start >= I2C_STRETCH_NS / 1000ULL) {
            return -1;
        }
        if (cam_gpio_level(I2C_SCL_PIN)) {
            return 0;
        }
        i2c_delay();
    }
    return -1;
}

static int i2c_start(uint64_t deadline, int repeated) {
    i2c_line(I2C_SDA_PIN, 1);
    i2c_delay();
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    i2c_delay();
    if (!repeated && !cam_gpio_level(I2C_SDA_PIN)) {
        return I2C_ERR;
    }
    i2c_line(I2C_SDA_PIN, 0);
    i2c_delay();
    i2c_line(I2C_SCL_PIN, 0);
    return 0;
}

static int i2c_stop(void) {
    i2c_line(I2C_SCL_PIN, 0);
    i2c_line(I2C_SDA_PIN, 0);
    i2c_delay();
    int rc = i2c_clock_high(us_now() + I2C_STRETCH_NS / 1000ULL);
    i2c_delay();
    i2c_line(I2C_SDA_PIN, 1);
    i2c_delay();
    i2c_line(I2C_SCL_PIN, 1);
    return rc;
}

static int i2c_put_bit(int value, uint64_t deadline) {
    i2c_line(I2C_SDA_PIN, value);
    i2c_delay();
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    i2c_delay();
    i2c_line(I2C_SCL_PIN, 0);
    return 0;
}

static int i2c_get_bit(uint64_t deadline) {
    i2c_line(I2C_SDA_PIN, 1);
    i2c_delay();
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    i2c_delay();
    int value = cam_gpio_level(I2C_SDA_PIN);
    i2c_line(I2C_SCL_PIN, 0);
    return value;
}

static int i2c_put_byte(uint8_t value, uint64_t deadline) {
    for (unsigned i = 0; i < 8u; i++) {
        if (i2c_put_bit(!!(value & (0x80u >> i)), deadline)) {
            return -1;
        }
    }
    int ack = i2c_get_bit(deadline);
    if (ack < 0) {
        return -1;
    }
    return ack == 0 ? 0 : I2C_NACK;
}

static int i2c_get_byte(uint8_t *out, int last, uint64_t deadline) {
    uint8_t value = 0;
    for (unsigned i = 0; i < 8u; i++) {
        int bit = i2c_get_bit(deadline);
        if (bit < 0) {
            return -1;
        }
        value = (uint8_t)((value << 1) | (unsigned)bit);
    }
    if (i2c_put_bit(last ? 1 : 0, deadline)) {
        return -1;
    }
    *out = value;
    return 0;
}

static int i2c_transfer(uint8_t addr, const uint8_t *tx, unsigned tx_len,
                        uint8_t *rx, unsigned rx_len) {
    uint64_t deadline = us_now() + I2C_XFER_NS / 1000ULL;
    int rc = i2c_start(deadline, 0);
    if (rc) {
        i2c_line(I2C_SDA_PIN, 1);
        i2c_line(I2C_SCL_PIN, 1);
        return rc;
    }
    rc = i2c_put_byte((uint8_t)(addr << 1), deadline);
    if (rc) {
        goto out;
    }
    for (unsigned i = 0; i < tx_len; i++) {
        rc = i2c_put_byte(tx[i], deadline);
        if (rc) {
            goto out;
        }
    }
    if (!rx_len) {
        rc = 0;
        goto out;
    }
    rc = i2c_start(deadline, 1);
    if (rc) {
        goto out;
    }
    rc = i2c_put_byte((uint8_t)((addr << 1) | 1u), deadline);
    if (rc) {
        goto out;
    }
    for (unsigned i = 0; i < rx_len; i++) {
        rc = i2c_get_byte(&rx[i], i + 1u == rx_len, deadline);
        if (rc) {
            goto out;
        }
    }
    rc = 0;
out:
    if (i2c_stop()) {
        rc = -1;
    }
    return rc;
}

static int xfer_retry(uint8_t addr, const uint8_t *tx, unsigned tx_len,
                      uint8_t *rx, unsigned rx_len) {
    int rc = 0;
    for (unsigned attempt = 0; attempt < 4u; attempt++) {
        rc = i2c_transfer(addr, tx, tx_len, rx, rx_len);
        if (rc == 0) {
            return 0;
        }
        cam_delay_us(200);
    }
    return rc;
}

int cam_i2c_init(void) {
    if (g_i2c_opened) {
        return 0;
    }
    cam_gpio_input(I2C_SDA_PIN, 3);
    cam_gpio_input(I2C_SCL_PIN, 3);
    cam_gpio_release(I2C_SDA_PIN, 1);
    cam_gpio_release(I2C_SCL_PIN, 1);
    g_i2c_opened = 1;
    cam_delay_us(1000);
    return 0;
}

static int map_status(int rc) {
    if (rc == 0) {
        return 0;
    }
    return rc == I2C_NACK ? 2 : 1;
}

int cam_i2c_write16(uint8_t addr, uint16_t reg, uint16_t val) {
    uint8_t tx[4] = {(uint8_t)(reg >> 8), (uint8_t)reg, (uint8_t)(val >> 8),
                     (uint8_t)val};
    int rc = xfer_retry(addr, tx, sizeof(tx), 0, 0);
    g_i2c_last_status = map_status(rc);
    return g_i2c_last_status == 0 ? 0 : -1;
}

int cam_i2c_write8(uint8_t addr, uint16_t reg, uint8_t val) {
    uint8_t tx[3] = {(uint8_t)(reg >> 8), (uint8_t)reg, val};
    int rc = xfer_retry(addr, tx, sizeof(tx), 0, 0);
    g_i2c_last_status = map_status(rc);
    return g_i2c_last_status == 0 ? 0 : -1;
}

int cam_i2c_read8(uint8_t addr, uint16_t reg, uint8_t *val) {
    uint8_t tx[2] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    uint8_t rx = 0;
    int rc = xfer_retry(addr, tx, sizeof(tx), &rx, 1);
    g_i2c_last_status = map_status(rc);
    if (g_i2c_last_status != 0) {
        return -1;
    }
    *val = rx;
    return 0;
}

int hi846_i2c_status(void) { return g_i2c_last_status; }
uint32_t hi846_chip_id(void) { return g_chip_id; }

static int write_list(const hi846_reg_t *regs, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        if (cam_i2c_write16(HI846_I2C_ADDR, regs[i].addr, regs[i].val) != 0) {
            cam_log("[camera] hi846 write %04x failed\n", regs[i].addr);
            return -1;
        }
    }
    return 0;
}

int hi846_power_on(void) {
    cam_gpio_input(HI846_RESET_GPIO, 0);
    cam_gpio_output(HI846_RESET_GPIO, 0);
    (void)cam_rails_sensor_supplies();
    cam_rails_mclk_pin();
    cam_delay_us(1000);
    cam_gpio_output(HI846_RESET_GPIO, 1);
    cam_delay_us(20000);
    return 0;
}

void hi846_power_off(void) {
    (void)hi846_stream(0);
    cam_gpio_output(HI846_RESET_GPIO, 0);
}

int hi846_identify(void) {
    uint8_t lo = 0, hi = 0;
    if (cam_i2c_read8(HI846_I2C_ADDR, 0x0f16, &lo) != 0 ||
        cam_i2c_read8(HI846_I2C_ADDR, 0x0f17, &hi) != 0) {
        g_chip_id = 0xffffffffu;
        return 0;
    }
    g_chip_id = ((uint32_t)hi << 8) | lo;
    return g_chip_id == HI846_CHIP_ID;
}

int hi846_init(void) {
    if (write_list(hi846_init_4lane,
                   sizeof(hi846_init_4lane) / sizeof(hi846_init_4lane[0])) !=
            0 ||
        write_list(hi846_mode_1280x720_config,
                   sizeof(hi846_mode_1280x720_config) /
                       sizeof(hi846_mode_1280x720_config[0])) != 0 ||
        write_list(hi846_mode_1280x720_mipi_4lane,
                   sizeof(hi846_mode_1280x720_mipi_4lane) /
                       sizeof(hi846_mode_1280x720_mipi_4lane[0])) != 0) {
        return -1;
    }
    if (cam_i2c_write16(HI846_I2C_ADDR, 0x0006, HI846_VTS) != 0 ||
        cam_i2c_write16(HI846_I2C_ADDR, 0x0008, 3800) != 0 ||
        cam_i2c_write16(HI846_I2C_ADDR, 0x0074, 0x0344) != 0 ||
        cam_i2c_write8(HI846_I2C_ADDR, 0x0077, 0x80) != 0) {
        return -1;
    }
    return 0;
}

int hi846_stream(int on) {
    if (cam_i2c_write8(HI846_I2C_ADDR, 0x0a00, on ? 1 : 0) != 0) {
        return -1;
    }
    if (on) {
        uint8_t rb = 0;
        cam_delay_us(2000);
        (void)cam_i2c_read8(HI846_I2C_ADDR, 0x0a00, &rb);
        cam_log("[camera] hi846 stream on mode=%x\n", rb);
    }
    return 0;
}

int hi846_set_exposure_lines(uint32_t lines) {
    uint32_t shutter = lines;
    uint32_t frame_len = HI846_VTS;
    if (!shutter) {
        return 0;
    }
    if (shutter < 6u) {
        shutter = 6;
    }
    if (shutter > 0xffffu - 6u) {
        shutter = 0xffffu - 6u;
    }
    if (shutter > frame_len - 6u) {
        frame_len = shutter + 6u;
        if (frame_len > 0xffffu) {
            frame_len = 0xffffu;
        }
    }
    if (cam_i2c_write16(HI846_I2C_ADDR, 0x0006, (uint16_t)frame_len) != 0 ||
        cam_i2c_write16(HI846_I2C_ADDR, 0x0074, (uint16_t)shutter) != 0) {
        return -1;
    }
    return 0;
}

int hi846_set_gain(uint32_t gain) {
    if (!gain) {
        return 0;
    }
    if (gain > 0xffu) {
        gain = 0xffu;
    }
    return cam_i2c_write8(HI846_I2C_ADDR, 0x0077, (uint8_t)gain);
}

int hi846_set_test_pattern(int on) {
    if (cam_i2c_write8(HI846_I2C_ADDR, 0x0a05, on ? 1 : 0) != 0 ||
        cam_i2c_write8(HI846_I2C_ADDR, 0x020a, on ? 1 : 0) != 0) {
        return -1;
    }
    return 0;
}

void hi846_dump_stream(void) {
    uint8_t mode = 0, vis = 0, tx = 0, tg = 0;
    (void)cam_i2c_read8(HI846_I2C_ADDR, 0x0a00, &mode);
    (void)cam_i2c_read8(HI846_I2C_ADDR, 0x0034, &vis);
    (void)cam_i2c_read8(HI846_I2C_ADDR, 0x0901, &tx);
    (void)cam_i2c_read8(HI846_I2C_ADDR, 0x004c, &tg);
    cam_log("[camera] hi846 mode=%x vis=%x mipi_tx=%x tg=%x\n", mode, vis, tx,
            tg);
}
