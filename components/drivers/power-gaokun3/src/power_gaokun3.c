/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Gaokun3 Huawei EC battery/adapter driver.  Bit-bangs open-drain I2C on
 * TLMM GPIO36 (SDA) / GPIO37 (SCL) at address 0x38 and samples the EC
 * adapter, charge state and 14-byte battery status block.
 */

#include "power.h"
#include "power_ops.h"
#include "libuser.h"
#include "mk.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TLMM_PA 0x0f100000ULL
#define TLMM_SIZE 0x00100000u
#define EC_ADDR 0x38u
#define EC_SDA_PIN 36u
#define EC_SCL_PIN 37u
#define EC_EN_GPIO 173u
#define EC_BAT_INIT_GPIO 41u
#define I2C_OK 0
#define I2C_ERR 1
#define I2C_NACK 2
#define I2C_XFER_US 100000ULL
#define I2C_STRETCH_US 25000ULL
#define I2C_HALF_US 3u

static uintptr_t g_tlmm;
static int g_opened;
static int g_battery_pending;
static power_status_t g_status;

static void pwr_log(const char *format, ...) {
    char line[256];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (n > 0) {
        if ((unsigned)n >= sizeof(line)) {
            n = (int)sizeof(line) - 1;
        }
        (void)mk_console_write_async(line, (unsigned long)n);
    }
}

static void set_error(const char *text) {
    if (!text) {
        return;
    }
    strncpy(g_status.last_error, text, sizeof(g_status.last_error) - 1);
    g_status.last_error[sizeof(g_status.last_error) - 1] = 0;
}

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

static uint64_t us_now(void) {
    uint64_t freq = cnt_frq();
    if (freq) {
        return (cnt_val() * 1000000ULL) / freq;
    }
    long ms = mk_monotonic_ms();
    return ms > 0 ? (uint64_t)ms * 1000ULL : 0;
}

static void delay_us(uint32_t us) {
    if (!us) {
        return;
    }
    if (us >= 1000u) {
        (void)mk_sleep_ticks((unsigned long)((us + 999u) / 1000u));
        return;
    }
    uint64_t freq = cnt_frq();
    if (freq) {
        uint64_t ticks = (freq * (uint64_t)us) / 1000000ULL;
        if (!ticks) {
            ticks = 1;
        }
        uint64_t start = cnt_val();
        while (cnt_val() - start < ticks) {
            __asm__ volatile("nop");
        }
    }
}

static uint32_t gpio_rd(unsigned pin, uint32_t off) {
    return *(volatile uint32_t *)(g_tlmm + (uintptr_t)pin * 0x1000u + off);
}

static void gpio_wr(unsigned pin, uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(g_tlmm + (uintptr_t)pin * 0x1000u + off) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void i2c_line(unsigned pin, int released) {
    if (released) {
        gpio_wr(pin, 0, gpio_rd(pin, 0) & ~(1u << 9));
    } else {
        gpio_wr(pin, 4, gpio_rd(pin, 4) & ~2u);
        gpio_wr(pin, 0, gpio_rd(pin, 0) | (1u << 9));
    }
}

static int i2c_level(unsigned pin) {
    return (gpio_rd(pin, 4) & 1u) != 0;
}

static int i2c_clock_high(uint64_t deadline) {
    uint64_t start = us_now();
    i2c_line(EC_SCL_PIN, 1);
    for (unsigned i = 0; i < 10000u; i++) {
        uint64_t now = us_now();
        if (now >= deadline || now - start >= I2C_STRETCH_US) {
            return -1;
        }
        if (i2c_level(EC_SCL_PIN)) {
            return 0;
        }
        delay_us(I2C_HALF_US);
    }
    return -1;
}

static int i2c_start(uint64_t deadline, int repeated) {
    i2c_line(EC_SDA_PIN, 1);
    delay_us(I2C_HALF_US);
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    delay_us(I2C_HALF_US);
    if (!repeated && !i2c_level(EC_SDA_PIN)) {
        return I2C_ERR;
    }
    i2c_line(EC_SDA_PIN, 0);
    delay_us(I2C_HALF_US);
    i2c_line(EC_SCL_PIN, 0);
    return 0;
}

static int i2c_stop(void) {
    i2c_line(EC_SCL_PIN, 0);
    i2c_line(EC_SDA_PIN, 0);
    delay_us(I2C_HALF_US);
    int rc = i2c_clock_high(us_now() + I2C_STRETCH_US);
    delay_us(I2C_HALF_US);
    i2c_line(EC_SDA_PIN, 1);
    delay_us(I2C_HALF_US);
    i2c_line(EC_SCL_PIN, 1);
    return rc;
}

static int i2c_put_bit(int value, uint64_t deadline) {
    i2c_line(EC_SDA_PIN, value);
    delay_us(I2C_HALF_US);
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    delay_us(I2C_HALF_US);
    i2c_line(EC_SCL_PIN, 0);
    return 0;
}

static int i2c_get_bit(uint64_t deadline) {
    i2c_line(EC_SDA_PIN, 1);
    delay_us(I2C_HALF_US);
    if (i2c_clock_high(deadline)) {
        return -1;
    }
    delay_us(I2C_HALF_US);
    int value = i2c_level(EC_SDA_PIN);
    i2c_line(EC_SCL_PIN, 0);
    return value;
}

static int i2c_put_byte(uint8_t v, uint64_t deadline) {
    for (unsigned i = 0; i < 8u; i++) {
        if (i2c_put_bit(!!(v & (0x80u >> i)), deadline)) {
            return -1;
        }
    }
    int ack = i2c_get_bit(deadline);
    if (ack < 0) {
        return -1;
    }
    return ack == 0 ? 0 : I2C_NACK;
}

static int i2c_get_byte(uint8_t *v, int last, uint64_t deadline) {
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
    *v = value;
    return 0;
}

static int ec_i2c_transfer(const uint8_t *tx, unsigned tx_len, uint8_t *rx,
                           unsigned rx_len) {
    if (!tx || !tx_len || tx_len > 8u || rx_len > 32u ||
        (rx_len && !rx)) {
        return -22;
    }
    uint64_t deadline = us_now() + I2C_XFER_US;
    int rc = i2c_start(deadline, 0);
    if (rc) {
        i2c_line(EC_SDA_PIN, 1);
        i2c_line(EC_SCL_PIN, 1);
        return rc;
    }
    rc = i2c_put_byte((uint8_t)(EC_ADDR << 1), deadline);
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
    rc = i2c_put_byte((uint8_t)((EC_ADDR << 1) | 1u), deadline);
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

static void ec_gpio_output(unsigned pin, int high) {
    uint32_t ctl = gpio_rd(pin, 0);
    if (high) {
        gpio_wr(pin, 4, gpio_rd(pin, 4) | 2u);
    } else {
        gpio_wr(pin, 4, gpio_rd(pin, 4) & ~2u);
    }
    ctl &= ~(0x0fu << 2);
    gpio_wr(pin, 0, ctl | (1u << 9));
}

static int ec_request(const uint8_t *tx, unsigned tx_len, uint8_t *rx,
                      unsigned rx_len) {
    int rc = ec_i2c_transfer(tx, tx_len, rx, rx_len);
    if (rc != 0 || !rx || rx[0] != 0) {
        set_error("EC NACK/error");
        delay_us(2500);
        return -1;
    }
    delay_us(2500);
    return 0;
}

static int ec_battery_init(void) {
    const uint8_t tx[4] = {0x02, 0xb2, 0x01, 0x90};
    uint8_t rx[2] = {0, 0};
    return ec_request(tx, sizeof(tx), rx, sizeof(rx));
}

static int ec_read_byte(uint8_t reg, uint8_t *value) {
    const uint8_t tx[4] = {0x02, 0x80, 0x01, reg};
    uint8_t rx[3] = {0, 0, 0};
    if (ec_request(tx, sizeof(tx), rx, sizeof(rx)) != 0) {
        return -1;
    }
    *value = rx[2];
    return 0;
}

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static const char *charge_name(unsigned state) {
    switch (state) {
    case POWER_CHARGE_DISCHARGING:
        return "discharging";
    case POWER_CHARGE_CHARGING:
        return "charging";
    case POWER_CHARGE_FULL:
        return "full";
    case POWER_CHARGE_NOT_CHARGING:
        return "idle-ac";
    default:
        return "unknown";
    }
}

static int ec_sample(power_status_t *out) {
    uint8_t adapter = 0, state = 0, final_adapter = 0, final_state = 0;
    uint8_t raw[14];
    memset(out, 0, sizeof(*out));
    if (ec_read_byte(0x81, &adapter) != 0) {
        return -1;
    }
    out->battery_present = (adapter & 2u) ? 1u : 0u;
    out->ac_online = (adapter & 1u) ? 1u : 0u;
    out->sys_status = adapter;
    if (!out->battery_present) {
        out->ready = 1;
        out->charge_state = POWER_CHARGE_UNKNOWN;
        return 0;
    }
    if (ec_read_byte(0x82, &state) != 0) {
        return -1;
    }
    for (unsigned i = 0; i < sizeof(raw); i++) {
        if (ec_read_byte((uint8_t)(0x90u + i), &raw[i]) != 0) {
            return -1;
        }
    }
    if (ec_read_byte(0x81, &final_adapter) != 0 ||
        ec_read_byte(0x82, &final_state) != 0 || adapter != final_adapter ||
        state != final_state) {
        set_error("EC state changed during sample");
        return -1;
    }
    unsigned cap = le16(raw);
    unsigned mv = le16(raw + 2);
    if (cap > 100u || mv < 2500u || mv > 20000u) {
        set_error("EC sample implausible");
        return -1;
    }
    out->capacity_percent = cap;
    out->voltage_mv = mv;
    uint16_t current = le16(raw + 10);
    out->current_ma = current < 0x8000u ? (int32_t)current
                                        : (int32_t)current - 65536;
    out->charge_status_raw = state;
    switch (state & 0x0bu) {
    case 1:
        out->charge_state = POWER_CHARGE_DISCHARGING;
        break;
    case 2:
        if (out->ac_online) {
            out->charge_state = POWER_CHARGE_CHARGING;
            out->charging = 1;
        }
        break;
    case 8:
        out->charge_state = POWER_CHARGE_FULL;
        break;
    case 0:
        if (out->ac_online) {
            out->charge_state = POWER_CHARGE_NOT_CHARGING;
        }
        break;
    default:
        break;
    }
    out->ready = 1;
    return 0;
}

static int ec_hw_open(void) {
    if (g_opened) {
        return 0;
    }
    if (!g_tlmm) {
        long va = mk_map_device(TLMM_PA, TLMM_SIZE);
        if (va <= 0) {
            set_error("TLMM map failed");
            return -1;
        }
        g_tlmm = (uintptr_t)va;
    }
    /* Keep the EC enabled; never pulse GPIO173 low. */
    ec_gpio_output(EC_EN_GPIO, 1);
    const unsigned pins[2] = {EC_SDA_PIN, EC_SCL_PIN};
    for (unsigned i = 0; i < 2; i++) {
        uint32_t ctl = gpio_rd(pins[i], 0);
        ctl &= ~((0x0fu << 2) | (1u << 9) | 3u | (7u << 6));
        gpio_wr(pins[i], 0, ctl | 3u);
        gpio_wr(pins[i], 4, gpio_rd(pins[i], 4) & ~2u);
    }
    g_battery_pending = !(gpio_rd(EC_BAT_INIT_GPIO, 4) & 1u);
    if (g_battery_pending) {
        ec_gpio_output(EC_BAT_INIT_GPIO, 1);
    }
    g_opened = 1;
    delay_us(2500);
    return 0;
}

int power_init(void) {
    memset(&g_status, 0, sizeof(g_status));
    set_error("");
    g_opened = 0;
    g_battery_pending = 0;
    if (ec_hw_open() != 0) {
        return -1;
    }
    return 0;
}

int power_poll(void) {
    if (ec_hw_open() != 0) {
        g_status.ready = 0;
        g_status.error = -1;
        g_status.failures++;
        return -1;
    }
    if (!(gpio_rd(EC_BAT_INIT_GPIO, 4) & 1u)) {
        ec_gpio_output(EC_BAT_INIT_GPIO, 1);
        g_battery_pending = 1;
    }
    if (g_battery_pending) {
        if (ec_battery_init() != 0) {
            g_status.ready = 0;
            g_status.error = -1;
            g_status.failures++;
            return -1;
        }
        g_battery_pending = 0;
    }
    power_status_t sample;
    g_status.polls++;
    if (ec_sample(&sample) != 0) {
        g_status.ready = 0;
        g_status.error = -1;
        g_status.failures++;
        if (g_status.failures <= 3u ||
            !(g_status.failures & (g_status.failures - 1u))) {
            pwr_log("[power] EC sample unavailable (%u): %s\n",
                    g_status.failures, g_status.last_error);
        }
        return -1;
    }
    unsigned prev_ready = g_status.ready;
    unsigned prev_ac = g_status.ac_online;
    unsigned prev_state = g_status.charge_state;
    unsigned prev_failures = g_status.failures;
    sample.polls = g_status.polls;
    sample.failures = 0;
    sample.error = 0;
    strncpy(sample.last_error, "", sizeof(sample.last_error));
    g_status = sample;
    strncpy(g_status.state_name, charge_name(g_status.charge_state),
            sizeof(g_status.state_name) - 1);
    if (!prev_ready || prev_failures || prev_ac != g_status.ac_online ||
        prev_state != g_status.charge_state) {
        pwr_log("[power] present=%u ac=%u state=%s cap=%u%% %umV %dmA\n",
                g_status.battery_present, g_status.ac_online,
                g_status.state_name, g_status.capacity_percent,
                g_status.voltage_mv, g_status.current_ma);
    }
    return 0;
}

int power_get_status(power_status_t *out) {
    if (!out) {
        return -22;
    }
    *out = g_status;
    return 0;
}

const oa_power_ops_t power_gaokun3_ops = {
    .init = power_init,
    .poll = power_poll,
    .get_status = power_get_status,
};
