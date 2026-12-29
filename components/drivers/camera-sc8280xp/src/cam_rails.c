/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP RPMh votes for CAMCC MMCX/MX power domains, camera NoC BCM
 * bandwidth, CSIPHY and HI846 sensor LDO rails.
 */

#include "cam_internal.h"

#include <string.h>

#define CMD_DB_MAGIC 0x0c0330dbu
#define CMD_DB_DATA_OFFSET 144u
#define CMD_DB_RSC_OFFSET 8u
#define CMD_DB_RSC_SIZE 16u
#define CMD_DB_ENTRY_SIZE 24u
#define CMD_DB_MAX_SLAVES 8u
#define CMD_DB_SIZE 0x00020000u
#define RSC_TCS_OFF 0x0d00u
#define RSC_IRQ_ENABLE 0x00u
#define RSC_IRQ_STATUS 0x04u
#define RSC_IRQ_CLEAR 0x08u
#define AMC_ENABLE (1u << 16)
#define AMC_TRIGGER (1u << 24)
#define WRITE_RESP_MSGID 0x00010108u

static struct {
    uint32_t control, status, cmd_enable;
    uint32_t msgid, addr, data, cmd_status, cmd_stride;
} g_rsc = {
    .control = 0x14u, .status = 0x18u, .cmd_enable = 0x1cu,
    .msgid = 0x30u, .addr = 0x34u, .data = 0x38u, .cmd_status = 0x3cu,
    .cmd_stride = 20u,
};

static int g_rpmh_failed;

static uint8_t cd8(uint32_t off) {
    return *(volatile uint8_t *)(g_cmddb_va + off);
}

static uint16_t cd16(uint32_t off) {
    return (uint16_t)(cd8(off) | ((uint16_t)cd8(off + 1) << 8));
}

static uint32_t cd32(uint32_t off) {
    return cam_rd(g_cmddb_va, off);
}

static int cmd_db_find(const char *name, uint32_t *addr, uint32_t *aux_off,
                       uint32_t *aux_len) {
    if (cd32(4) != CMD_DB_MAGIC) {
        return -1;
    }
    for (unsigned i = 0; i < CMD_DB_MAX_SLAVES; i++) {
        uint32_t h = CMD_DB_RSC_OFFSET + i * CMD_DB_RSC_SIZE;
        if (!cd16(h)) {
            continue;
        }
        uint32_t start = CMD_DB_DATA_OFFSET + cd16(h + 2);
        uint32_t count = cd16(h + 6);
        if (start >= CMD_DB_SIZE ||
            count > (CMD_DB_SIZE - start) / CMD_DB_ENTRY_SIZE) {
            return -1;
        }
        for (uint32_t j = 0; j < count; j++) {
            uint32_t e = start + j * CMD_DB_ENTRY_SIZE;
            unsigned k;
            for (k = 0; k < 8u; k++) {
                uint8_t expect = (uint8_t)(k < strlen(name) ? name[k] : 0);
                if (cd8(e + k) != expect) {
                    break;
                }
            }
            if (k != 8u) {
                continue;
            }
            if (addr) {
                *addr = cd32(e + 16);
            }
            uint32_t aux = CMD_DB_DATA_OFFSET + cd16(h + 4) + cd16(e + 22);
            uint32_t len = cd16(e + 20);
            if (aux > CMD_DB_SIZE || len > CMD_DB_SIZE - aux) {
                return -1;
            }
            if (aux_off) {
                *aux_off = aux;
            }
            if (aux_len) {
                *aux_len = len;
            }
            return 0;
        }
    }
    return -1;
}

static void rsc_detect(void) {
    uint32_t id = cam_rd(g_rsc_va, 0);
    if (((id >> 16) & 0xffu) >= 3u) {
        g_rsc.control = 0x24;
        g_rsc.status = 0x28;
        g_rsc.cmd_enable = 0x2c;
        g_rsc.msgid = 0x34;
        g_rsc.addr = 0x38;
        g_rsc.data = 0x3c;
        g_rsc.cmd_status = 0x40;
        g_rsc.cmd_stride = 24;
    }
}

static uint32_t rsc_reg(uint32_t cmd, uint32_t reg) {
    uint32_t base = RSC_TCS_OFF + cmd * g_rsc.cmd_stride + reg;
    return cam_rd(g_rsc_va, base);
}

static void rsc_wr(uint32_t cmd, uint32_t reg, uint32_t val) {
    uint32_t base = RSC_TCS_OFF + cmd * g_rsc.cmd_stride + reg;
    cam_wr(g_rsc_va, base, val);
}

static int rsc_sync(uint32_t cmd, uint32_t reg, uint32_t val) {
    rsc_wr(cmd, reg, val);
    for (unsigned i = 0; i < 100000u; i++) {
        if (rsc_reg(cmd, reg) == val) {
            return 0;
        }
        cam_delay_us(1);
    }
    return -1;
}

static int irq_bit_clear(void) {
    cam_wr(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_CLEAR, 1);
    for (unsigned i = 0; i < 100000u; i++) {
        if (!(cam_rd(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_STATUS) & 1u)) {
            return 0;
        }
        cam_delay_us(1);
    }
    return -1;
}

static int rpmh_write_owned(uint32_t address, uint32_t data) {
    if (g_rpmh_failed) {
        return -1;
    }
    uint32_t control = rsc_reg(0, g_rsc.control);
    if ((control & (AMC_ENABLE | AMC_TRIGGER)) ||
        !(rsc_reg(0, g_rsc.status) & 1u)) {
        goto fail;
    }
    control &= ~AMC_TRIGGER;
    if (rsc_sync(0, g_rsc.control, control) ||
        rsc_sync(0, g_rsc.control, control & ~AMC_ENABLE) ||
        rsc_sync(0, g_rsc.cmd_enable, 0)) {
        goto fail;
    }
    if (irq_bit_clear() != 0) {
        goto fail;
    }
    cam_wr(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_ENABLE,
           cam_rd(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_ENABLE) | 1u);
    rsc_wr(0, g_rsc.msgid, WRITE_RESP_MSGID);
    rsc_wr(0, g_rsc.addr, address);
    rsc_wr(0, g_rsc.data, data);
    if (rsc_sync(0, g_rsc.cmd_enable, 1) ||
        rsc_sync(0, g_rsc.control, AMC_ENABLE)) {
        goto fail;
    }
    rsc_wr(0, g_rsc.control, AMC_ENABLE | AMC_TRIGGER);
    unsigned wait = 0;
    for (; wait < 1000000u; wait++) {
        if (cam_rd(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_STATUS) & 1u) {
            break;
        }
        cam_delay_us(1);
    }
    if (wait == 1000000u) {
        goto fail;
    }
    if (rsc_sync(0, g_rsc.control, rsc_reg(0, g_rsc.control) & ~AMC_TRIGGER) ||
        rsc_sync(0, g_rsc.control, 0) ||
        rsc_sync(0, g_rsc.cmd_enable, 0)) {
        goto fail;
    }
    cam_wr(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_CLEAR, 1);
    for (unsigned i = 0; i < 100000u; i++) {
        if (!(cam_rd(g_rsc_va, RSC_TCS_OFF + RSC_IRQ_STATUS) & 1u) &&
            (rsc_reg(0, g_rsc.status) & 1u)) {
            return 0;
        }
        cam_delay_us(1);
    }
    return -1;
fail:
    g_rpmh_failed = 1;
    cam_log("[camera] RPMh write addr=%x data=%x failed ctrl=%x st=%x\n",
            address, data, rsc_reg(0, g_rsc.control),
            rsc_reg(0, g_rsc.status));
    return -1;
}

static int rpmh_write(uint32_t address, uint32_t data) {
    if (g_rpmh_failed) {
        return -1;
    }
    return rpmh_write_owned(address, data);
}

static int rpmh_supply(const char *name, unsigned millivolts) {
    uint32_t addr = 0;
    if (cmd_db_find(name, &addr, 0, 0) != 0 || !addr || (addr & 15u) ||
        (addr >> 16) != 4u) {
        cam_log("[camera] RPMh resource %s unavailable (%08x)\n", name, addr);
        return -1;
    }
    if (rpmh_write(addr, millivolts) || rpmh_write(addr + 8, 7) ||
        rpmh_write(addr + 4, 1)) {
        return -1;
    }
    cam_log("[camera] RPMh %s=%umV enabled\n", name, millivolts);
    return 0;
}

static int rpmh_vote_pd(const char *name) {
    uint32_t addr = 0, aux_off = 0, aux_len = 0;
    if (cmd_db_find(name, &addr, &aux_off, &aux_len) != 0 || !addr) {
        cam_log("[camera] RPMh power domain %s not found\n", name);
        return -1;
    }
    unsigned n = aux_len / 2u;
    unsigned count = n;
    for (unsigned i = 1; i < n; i++) {
        if (!cd16(aux_off + i * 2u)) {
            count = i;
            break;
        }
    }
    if (!count) {
        count = 1;
    }
    uint32_t corner = count - 1u;
    if (rpmh_write(addr, corner)) {
        return -1;
    }
    cam_log("[camera] RPMh %s addr=%x corner=%u\n", name, addr, corner);
    return 0;
}

static int rpmh_bcm_max(const char *name) {
    uint32_t addr = 0;
    if (cmd_db_find(name, &addr, 0, 0) != 0 || !addr) {
        cam_log("[camera] RPMh BCM %s missing\n", name);
        return -1;
    }
    if (rpmh_write(addr, 0x60003fffu)) {
        return -1;
    }
    cam_log("[camera] RPMh BCM %s addr=%x max\n", name, addr);
    return 0;
}

int cam_rails_init(void) {
    rsc_detect();
    int rc = 0;
    if (rpmh_vote_pd("mmcx.lvl") != 0) {
        rc = -1;
    }
    if (rpmh_vote_pd("mx.lvl") != 0) {
        rc = -1;
    }
    if (rpmh_bcm_max("MM0") != 0) {
        rc = -1;
    }
    if (rpmh_bcm_max("MM1") != 0) {
        rc = -1;
    }
    if (rpmh_supply("ldob3", 1200) != 0) {
        rc = -1;
    }
    if (rpmh_supply("ldob6", 880) != 0) {
        rc = -1;
    }
    cam_delay_us(1000);
    return rc;
}

int cam_rails_sensor_supplies(void) {
    int rc = 0;
    if (rpmh_supply("ldoc11", 2800) != 0) {
        rc = -1;
    }
    cam_delay_us(2000);
    cam_gpio_input(44, 0);
    cam_gpio_output(44, 1);
    cam_delay_us(2000);
    if (rpmh_supply("ldoc2", 1800) != 0) {
        rc = -1;
    }
    cam_delay_us(2000);
    return rc;
}

void cam_rails_mclk_pin(void) {
    uintptr_t base = g_tlmm_va + 17u * 0x1000u;
    uint32_t ctl = cam_rd(base, 0);
    ctl &= ~((0x0fu << 2) | (7u << 6) | 3u);
    ctl |= (1u << 2) | (2u << 6);
    cam_wr(base, 0, ctl);
}
