/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP LPASS resource votes, WSA macro, SoundWire master and WSA8835
 * speaker amplifier bring-up.
 */

#include "snd_internal.h"

#include <string.h>

#define LP_VA_PA 0x03370000u
#define LP_WSA_PA 0x03240000u
#define LP_SWR_PA 0x03250000u
#define LP_CGCR_PA 0x032a9000u
#define LP_PINS_PA 0x033ca000u
#define LP_SLEW_PA 0x0355a000u
#define LP_AMP_PA 0x0f1b2000u

#define LP_REQUEST 0x0100100fu
#define LP_RELEASE 0x01001010u
#define LP_REQUEST_RSP 0x02001002u
#define LP_RELEASE_RSP 0x02001003u
#define LP_CORE_PARAM 0x08001032u
#define LP_CLOCK_PARAM 0x0800102cu

typedef struct {
    uintptr_t va;
    uintptr_t wsa;
    uintptr_t swr;
    uintptr_t cgcr;
    uintptr_t pins;
    uintptr_t slew;
    uintptr_t amp;
    int phase;
    int result;
    int response;
    uint32_t status;
    uint32_t token;
    unsigned acquired;
    unsigned prepared;
    unsigned waiting;
    unsigned cursor;
    unsigned release_cursor;
    unsigned last;
    uint32_t held;
    uint32_t found;
    uint8_t devices[3];
    uint64_t deadline;
    struct {
        uintptr_t addr;
        uint32_t old;
        uint32_t mask;
    } saved[32];
    unsigned saved_count;
    snd_swr_bus_t bus;
    snd_swr_bus_t macro;
} lpass_state_t;

static lpass_state_t g_lp;

typedef struct {
    uint32_t id;
    uint8_t core;
    uint8_t optional;
    const char *name;
} lpass_resource_t;

static const lpass_resource_t g_resources[] = {
    {1, 1, 0, "macro-core"},
    {2, 1, 0, "DCODEC-core"},
    {0x30c, 0, 0, "TX-mclk"},
    {0x30d, 0, 0, "TX-npl"},
    {0x30c, 0, 0, "VA-mclk"},
    {0x30d, 0, 0, "VA-npl"},
    {0x314, 0, 0, "WSA-mclk"},
    {0x315, 0, 0, "WSA-npl"},
    {0x307, 0, 1, "VA-mclk-extra"},
    {0x308, 0, 1, "VA-2x-mclk"},
};

#define LP_RESOURCE_COUNT \
    (sizeof(g_resources) / sizeof(g_resources[0]))

static inline uint32_t lp_rd(uintptr_t addr) {
    uint32_t value = *(volatile uint32_t *)addr;
    snd_dmb();
    return value;
}

static inline void lp_wr(uintptr_t addr, uint32_t value) {
    *(volatile uint32_t *)addr = value;
    snd_barrier();
}

static void lp_update(uintptr_t addr, uint32_t mask, uint32_t value) {
    uint32_t before = lp_rd(addr);
    unsigned i;
    for (i = 0; i < g_lp.saved_count; i++) {
        if (g_lp.saved[i].addr == addr) {
            break;
        }
    }
    if (i == g_lp.saved_count) {
        if (i == sizeof(g_lp.saved) / sizeof(g_lp.saved[0])) {
            g_lp.result = -1;
            return;
        }
        g_lp.saved[i].addr = addr;
        g_lp.saved[i].old = before;
        g_lp.saved[i].mask = 0;
        g_lp.saved_count++;
    }
    g_lp.saved[i].mask |= mask;
    lp_wr(addr, (before & ~mask) | (value & mask));
}

static void lp_restore(void) {
    while (g_lp.saved_count) {
        unsigned i = --g_lp.saved_count;
        uintptr_t addr = g_lp.saved[i].addr;
        uint32_t mask = g_lp.saved[i].mask;
        lp_wr(addr, (lp_rd(addr) & ~mask) | (g_lp.saved[i].old & mask));
    }
}

static uint32_t lp_swr_rd(void *context, uint32_t offset) {
    (void)context;
    return lp_rd(g_lp.swr + offset);
}

static void lp_swr_wr(void *context, uint32_t offset, uint32_t value) {
    (void)context;
    lp_wr(g_lp.swr + offset, value);
}

static uint32_t lp_macro_rd(void *context, uint32_t offset) {
    (void)context;
    return lp_rd(g_lp.wsa + offset);
}

static void lp_macro_wr(void *context, uint32_t offset, uint32_t value) {
    (void)context;
    lp_wr(g_lp.wsa + offset, value);
}

/* ---- SoundWire byte register access ------------------------------------ */

static int swr_tx_space(snd_swr_bus_t *bus, int empty) {
    uint64_t deadline = snd_now_ms() + 20u;
    do {
        uint32_t outstanding = (bus->read(bus->context, 0x30c) >> 8) & 31u;
        if (empty ? !outstanding : outstanding < bus->write_depth) {
            return 0;
        }
        snd_delay_us(50);
    } while (snd_now_ms() < deadline);
    return -1;
}

static uint32_t swr_command(uint8_t *id, uint8_t device, uint16_t address,
                            uint8_t data) {
    *id = *id < 14u ? (uint8_t)(*id + 1u) : 0u;
    return (uint32_t)address | ((uint32_t)*id << 16) |
           ((uint32_t)device << 20) | ((uint32_t)data << 24);
}

static int swr_valid(const snd_swr_bus_t *bus, uint8_t device) {
    return bus && bus->read && bus->write && bus->write_depth &&
           bus->write_depth <= 31u && device >= 1u && device <= 11u;
}

int snd_swr_read8(snd_swr_bus_t *bus, uint8_t device, uint16_t address,
                  uint8_t *value) {
    if (!swr_valid(bus, device) || !value || swr_tx_space(bus, 0) != 0) {
        return -1;
    }
    uint32_t command = swr_command(&bus->read_id, device, address, 1);
    bus->write(bus->context, 0x304, command);
    uint64_t deadline = snd_now_ms() + 20u;
    do {
        if ((bus->read(bus->context, 0x30c) >> 16) & 31u) {
            uint32_t result = bus->read(bus->context, 0x318);
            if (((result >> 8) & 15u) == bus->read_id) {
                *value = (uint8_t)(result & 255u);
                return 0;
            }
            return -1;
        }
        snd_delay_us(50);
    } while (snd_now_ms() < deadline);
    return -1;
}

int snd_swr_write8(snd_swr_bus_t *bus, uint8_t device, uint16_t address,
                   uint8_t value) {
    if (!swr_valid(bus, device) || swr_tx_space(bus, 0) != 0) {
        return -1;
    }
    bus->write(bus->context, 0x300,
               swr_command(&bus->write_id, device, address, value));
    return swr_tx_space(bus, 1);
}

int snd_swr_switch_bank(snd_swr_bus_t *bus, uint8_t bank,
                        uint8_t frame_control) {
    if (!swr_valid(bus, 1) || bank > 1u || swr_tx_space(bus, 1) != 0) {
        return -1;
    }
    bus->write(bus->context, 0x208, 0x580);
    if (bus->read(bus->context, 0x200) & 0x580u) {
        return -1;
    }
    uint32_t command = ((uint32_t)frame_control << 24) | 0x00ff0000u |
                       (0x60u + 16u * bank);
    bus->write(bus->context, 0x300, command);
    if (swr_tx_space(bus, 1) != 0) {
        return -1;
    }
    uint64_t deadline = snd_now_ms() + 100u;
    do {
        uint32_t status = bus->read(bus->context, 0x200);
        if (status & 0x180u) {
            return -1;
        }
        if ((status & 0x400u) &&
            (bus->read(bus->context, 0x104c) & 1u) == bank) {
            bus->write(bus->context, 0x208, 0x400);
            return 0;
        }
        snd_delay_us(50);
    } while (snd_now_ms() < deadline);
    return -1;
}

/* ---- WSA8835-v2 amplifier and WSA macro tables ------------------------- */

typedef struct {
    uint16_t reg;
    uint8_t value;
} wsa_reg_t;

static const wsa_reg_t g_amp_init[] = {
    {0x3416, 0x00}, {0x301d, 0x02}, {0x3433, 0x0a}, {0x3434, 0x08},
    {0x3435, 0xf3}, {0x3436, 0x07}, {0x3437, 0x79}, {0x3438, 0x02},
    {0x3439, 0x0b}, {0x343a, 0x02}, {0x343b, 0x8a}, {0x343c, 0x9b},
    {0x343d, 0x68}, {0x343e, 0x54}, {0x343f, 0xf2}, {0x3440, 0x20},
    {0x3441, 0x83}, {0x3442, 0x7f}, {0x3443, 0x9d}, {0x3444, 0x82},
    {0x3445, 0x8b}, {0x3446, 0x9b}, {0x3447, 0x3f}, {0x300d, 0x20},
    {0x346c, 0x92}, {0x346e, 0x0f}, {0x3044, 0xc4}, {0x347d, 0x0f},
    {0x347e, 0x00}, {0x347f, 0x01}, {0x347c, 0x01}, {0x3478, 0x1a},
    {0x3479, 0x2c}, {0x3424, 0x02}, {0x3425, 0x02}, {0x3581, 0x49},
    {0x3582, 0x80}, {0x3583, 0xc9}, {0x3584, 0x40}, {0x3478, 0x1b},
    {0x3019, 0x00}, {0x301e, 0x85}, {0x301e, 0x87}, {0x305d, 0x14},
    {0x305e, 0x1b}, {0x3053, 0xe2},
};

static const wsa_reg_t g_macro_init[] = {
    {0x0100, 0x00}, {0x0104, 0x00}, {0x0108, 0x00}, {0x010c, 0x00},
    {0x0110, 0x00}, {0x0114, 0x00}, {0x0118, 0x00}, {0x0400, 0x04},
    {0x0404, 0x00}, {0x0408, 0x64}, {0x040c, 0x8f}, {0x0410, 0x00},
    {0x0414, 0x00}, {0x0418, 0x04}, {0x041c, 0x7e}, {0x0420, 0x00},
    {0x0424, 0x04}, {0x0428, 0x08}, {0x042c, 0x00}, {0x0430, 0x00},
    {0x0438, 0x00}, {0x043c, 0x00}, {0x0440, 0x00}, {0x0444, 0x08},
    {0x0448, 0x00}, {0x044c, 0x00}, {0x0484, 0x00}, {0x0488, 0x64},
    {0x048c, 0x8f}, {0x0490, 0x00}, {0x0494, 0x00}, {0x0498, 0x04},
    {0x049c, 0x7e}, {0x04a0, 0x00}, {0x04a4, 0x04}, {0x04a8, 0x08},
    {0x04ac, 0x00}, {0x04b0, 0x00}, {0x04b8, 0x00}, {0x04bc, 0x00},
    {0x04c0, 0x00}, {0x04c4, 0x08}, {0x04c8, 0x00}, {0x04cc, 0x00},
    {0x0500, 0x00}, {0x0504, 0xd0}, {0x0508, 0x89}, {0x050c, 0x04},
    {0x0540, 0x00}, {0x0544, 0xd0}, {0x0548, 0x89}, {0x054c, 0x04},
    {0x0580, 0x60}, {0x0584, 0xdb}, {0x0588, 0xff}, {0x058c, 0x35},
    {0x0590, 0xff}, {0x0594, 0x00}, {0x0598, 0x01}, {0x059c, 0x28},
    {0x05c0, 0x60}, {0x05c4, 0xdb}, {0x05c8, 0xff}, {0x05cc, 0x35},
    {0x05d0, 0xff}, {0x05d4, 0x00}, {0x05d8, 0x01}, {0x05dc, 0x28},
    {0x0600, 0x00}, {0x0604, 0x38}, {0x0640, 0x00}, {0x0644, 0x38},
};

static struct {
    snd_swr_bus_t *bus;
    snd_swr_bus_t *macro;
    uint8_t device[2];
    unsigned opened;
    unsigned masters;
    unsigned slaves;
    struct {
        uint16_t reg;
        uint32_t old;
    } master[128];
    struct {
        uint16_t reg;
        uint8_t device;
        uint8_t old;
    } slave[160];
} g_wsa;

static int amp_write(uint8_t device, uint16_t reg, uint8_t mask, uint8_t value,
                     unsigned save) {
    uint8_t old = 0, actual = 0;
    if (snd_swr_read8(g_wsa.bus, device, reg, &old) != 0) {
        snd_log("[snd] amp read failed dev=%u reg=%x\n", device, reg);
        return -1;
    }
    if (save) {
        unsigned i;
        for (i = 0; i < g_wsa.slaves; i++) {
            if (g_wsa.slave[i].reg == reg &&
                g_wsa.slave[i].device == device) {
                break;
            }
        }
        if (i == g_wsa.slaves) {
            if (i == sizeof(g_wsa.slave) / sizeof(g_wsa.slave[0])) {
                return -1;
            }
            g_wsa.slave[i].reg = reg;
            g_wsa.slave[i].device = device;
            g_wsa.slave[i].old = old;
            g_wsa.slaves++;
        }
    }
    value = (uint8_t)((old & ~mask) | (value & mask));
    if (snd_swr_write8(g_wsa.bus, device, reg, value) != 0 ||
        snd_swr_read8(g_wsa.bus, device, reg, &actual) != 0) {
        snd_log("[snd] amp access failed dev=%u reg=%x\n", device, reg);
        return -1;
    }
    if ((actual & mask) == (value & mask)) {
        return 0;
    }
    snd_log("[snd] amp mismatch dev=%u reg=%x want=%x got=%x mask=%x\n", device,
            reg, value, actual, mask);
    return -1;
}

static int macro_write(uint16_t reg, uint32_t mask, uint32_t value) {
    uint32_t old = g_wsa.macro->read(g_wsa.macro->context, reg);
    unsigned i;
    for (i = 0; i < g_wsa.masters; i++) {
        if (g_wsa.master[i].reg == reg) {
            break;
        }
    }
    if (i == g_wsa.masters) {
        if (i == sizeof(g_wsa.master) / sizeof(g_wsa.master[0])) {
            return -1;
        }
        g_wsa.master[i].reg = reg;
        g_wsa.master[i].old = old;
        g_wsa.masters++;
    }
    value = (old & ~mask) | (value & mask);
    g_wsa.macro->write(g_wsa.macro->context, reg, value);
    uint32_t actual = g_wsa.macro->read(g_wsa.macro->context, reg);
    if ((actual & mask) == (value & mask)) {
        return 0;
    }
    snd_log("[snd] macro mismatch reg=%x want=%x got=%x mask=%x\n", reg, value,
            actual, mask);
    return -1;
}

int snd_lpass_enable(unsigned enable) {
    if (!g_wsa.bus || (enable && !g_wsa.opened)) {
        return -1;
    }
    int rc = 0;
    for (unsigned side = 0; side < 2u; side++) {
        uint8_t dev = g_wsa.device[side];
        if (enable) {
            if (amp_write(dev, 0x346d, 1, 1, 1) ||
                amp_write(dev, 0x3410, 1, 1, 1)) {
                rc = -1;
            }
        } else {
            if (amp_write(dev, 0x3410, 1, 0, 1) ||
                amp_write(dev, 0x346d, 1, 0, 1)) {
                rc = -1;
            }
        }
    }
    if (enable && !rc) {
        snd_delay_ms(2);
        for (unsigned side = 0; side < 2u; side++) {
            uint8_t control = 0, status = 0, error = 0;
            uint8_t dev = g_wsa.device[side];
            if (snd_swr_read8(g_wsa.bus, dev, 0x3410, &control) ||
                snd_swr_read8(g_wsa.bus, dev, 0x3413, &status) ||
                snd_swr_read8(g_wsa.bus, dev, 0x3414, &error)) {
                rc = -1;
                continue;
            }
            snd_log("[snd] amp dev=%u ctrl=%x state=%x err=%x\n", dev, control,
                    status, error);
            if (!(control & 1u) || error) {
                rc = -1;
            }
        }
    }
    if (rc && enable) {
        (void)snd_lpass_enable(0);
    }
    return rc;
}

static int wsa_close(void) {
    if (!g_wsa.bus) {
        return 0;
    }
    int rc = snd_lpass_enable(0);
    while (g_wsa.slaves) {
        unsigned i = --g_wsa.slaves;
        if (amp_write(g_wsa.slave[i].device, g_wsa.slave[i].reg, 255,
                      g_wsa.slave[i].old, 0)) {
            rc = -1;
        }
    }
    while (g_wsa.masters) {
        unsigned i = --g_wsa.masters;
        g_wsa.macro->write(g_wsa.macro->context, g_wsa.master[i].reg,
                           g_wsa.master[i].old);
        if (g_wsa.macro->read(g_wsa.macro->context, g_wsa.master[i].reg) !=
            g_wsa.master[i].old) {
            rc = -1;
        }
    }
    g_wsa.opened = 0;
    if (!rc) {
        g_wsa.bus = 0;
    }
    return rc;
}

static int wsa_open(snd_swr_bus_t *bus, snd_swr_bus_t *macro, uint8_t left,
                    uint8_t right) {
    if (g_wsa.bus || !bus || !macro || !macro->read || !macro->write || !left ||
        !right || left > 11u || right > 11u || left == right) {
        return -1;
    }
    memset(&g_wsa, 0, sizeof(g_wsa));
    g_wsa.bus = bus;
    g_wsa.macro = macro;
    g_wsa.device[0] = left;
    g_wsa.device[1] = right;
    for (unsigned side = 0; side < 2u; side++) {
        uint8_t variant = 0, revision = 0, pa = 0;
        uint8_t dev = g_wsa.device[side];
        if (snd_swr_read8(bus, dev, 0x3580, &variant) ||
            (variant & 15u) != 5u ||
            snd_swr_read8(bus, dev, 0x3401, &revision) || revision != 1u ||
            snd_swr_read8(bus, dev, 0x3410, &pa) || (pa & 1u)) {
            goto fail;
        }
        for (unsigned i = 0; i < sizeof(g_amp_init) / sizeof(g_amp_init[0]);
             i++) {
            if (amp_write(dev, g_amp_init[i].reg, 255, g_amp_init[i].value,
                          1)) {
                goto fail;
            }
        }
        if (amp_write(dev, 0x3408, 2, 0, 1) ||
            amp_write(dev, 0x3039, 8, 0, 1) ||
            amp_write(dev, 0x346c, 0xf7, 0x92, 1) ||
            amp_write(dev, 0x346d, 0x3f, 0x1c, 1)) {
            goto fail;
        }
    }
    for (unsigned i = 0; i < sizeof(g_macro_init) / sizeof(g_macro_init[0]);
         i++) {
        if (macro_write(g_macro_init[i].reg, 255, g_macro_init[i].value)) {
            goto fail;
        }
    }
    if (macro_write(0x100, 0x3f, 1) || macro_write(0x108, 0x3f, 2) ||
        macro_write(0x104, 0x3f, 0) || macro_write(0x10c, 0x3f, 0)) {
        goto fail;
    }
    for (unsigned ch = 0; ch < 2u; ch++) {
        unsigned rx = ch * 0x80u;
        unsigned comp = ch * 0x40u;
        unsigned boost = ch * 0x40u;
        if (macro_write(0x408 + rx, 8, 8) ||
            macro_write(0x410 + rx, 3, 3) ||
            macro_write(0x430 + rx, 0x3f, 0x11) ||
            macro_write(0x404 + rx, 4, 4) ||
            macro_write(0x44c + rx, 1, 1) ||
            macro_write(0x400 + rx, 0x3f, 0x34) ||
            macro_write(0x414 + rx, 255, 0xfd) ||
            macro_write(0x428 + rx, 1, 1) ||
            macro_write(0x444 + rx, 1, 1) ||
            macro_write(0x58c + comp, 0x80, 0) ||
            macro_write(0x59c + comp, 1, 0) ||
            macro_write(0x504 + boost, 0x7c, 0x44) ||
            macro_write(0x580 + comp, 1, 1) ||
            macro_write(0x580 + comp, 2, 2) ||
            macro_write(0x580 + comp, 2, 0) ||
            macro_write(0x404 + rx, 2, 2) ||
            macro_write(0x408 + rx, 1, 1) ||
            macro_write(0x500 + boost, 0x10, 0x10) ||
            macro_write(0x400 + rx, 0x10, 0)) {
            goto fail;
        }
    }
    for (unsigned side = 0; side < 2u; side++) {
        if (amp_write(g_wsa.device[side], 0x3426, 15, 7, 1) ||
            amp_write(g_wsa.device[side], 0x344b, 1, 1, 1)) {
            goto fail;
        }
    }
    g_wsa.opened = 1;
    snd_log("[snd] WSA8835-v2 stereo output configured\n");
    return 0;

fail:
    snd_log("[snd] WSA output configuration failed, restoring\n");
    (void)wsa_close();
    return -1;
}

/* ---- SoundWire data ports ---------------------------------------------- */

typedef struct {
    snd_swr_bus_t *bus;
    struct {
        uint32_t addr;
        uint32_t old;
    } master[40];
    struct {
        uint16_t addr;
        uint8_t device;
        uint8_t old;
    } slave[32];
    unsigned masters;
    unsigned slaves;
    unsigned original_bank;
    unsigned switch_sent;
    uint8_t frame_control;
    uint8_t devices[2];
} swr_stream_journal_t;

static swr_stream_journal_t g_stream;
static unsigned g_stream_open;

static int stream_master_write(swr_stream_journal_t *j, uint32_t reg,
                               uint32_t value, int verify) {
    if (j->masters == sizeof(j->master) / sizeof(j->master[0])) {
        return -1;
    }
    j->master[j->masters].addr = reg;
    j->master[j->masters].old = j->bus->read(j->bus->context, reg);
    j->masters++;
    j->bus->write(j->bus->context, reg, value);
    if (!verify) {
        return 0;
    }
    uint32_t actual = j->bus->read(j->bus->context, reg);
    if (actual == value) {
        return 0;
    }
    snd_log("[snd] SWR master mismatch reg=%x want=%x got=%x\n", reg, value,
            actual);
    return -1;
}

static int stream_slave_write(swr_stream_journal_t *j, uint8_t device,
                              uint16_t reg, uint8_t mask, uint8_t value) {
    uint8_t old = 0, actual = 0;
    if (j->slaves == sizeof(j->slave) / sizeof(j->slave[0]) ||
        snd_swr_read8(j->bus, device, reg, &old) != 0) {
        return -1;
    }
    j->slave[j->slaves].addr = reg;
    j->slave[j->slaves].device = device;
    j->slave[j->slaves].old = old;
    j->slaves++;
    value = (uint8_t)((old & ~mask) | (value & mask));
    if (snd_swr_write8(j->bus, device, reg, value) != 0 ||
        snd_swr_read8(j->bus, device, reg, &actual) != 0) {
        return -1;
    }
    if (actual == value) {
        return 0;
    }
    snd_log("[snd] SWR port mismatch dev=%u reg=%x want=%x got=%x\n", device,
            reg, value, actual);
    return -1;
}

static int stream_restore(swr_stream_journal_t *j) {
    int result = 0;
    if (j->switch_sent) {
        unsigned bank = j->original_bank;
        if (snd_swr_switch_bank(j->bus, (uint8_t)bank, j->frame_control)) {
            return -1;
        }
        for (unsigned side = 0; side < 2u; side++) {
            uint8_t status = 0;
            if (snd_swr_read8(j->bus, j->devices[side], 0x44, &status) ||
                ((status >> 6) & 1u) != bank) {
                return -1;
            }
        }
    }
    while (j->slaves) {
        unsigned i = --j->slaves;
        uint8_t actual = 0;
        if (snd_swr_write8(j->bus, j->slave[i].device, j->slave[i].addr,
                           j->slave[i].old) ||
            snd_swr_read8(j->bus, j->slave[i].device, j->slave[i].addr,
                          &actual) ||
            actual != j->slave[i].old) {
            result = -1;
        }
    }
    while (j->masters) {
        unsigned i = --j->masters;
        j->bus->write(j->bus->context, j->master[i].addr, j->master[i].old);
        if (j->bus->read(j->bus->context, j->master[i].addr) !=
            j->master[i].old) {
            result = -1;
        }
    }
    return result;
}

static int stream_configure(snd_swr_bus_t *bus, uint8_t left, uint8_t right) {
    static const uint8_t interval[6] = {7, 31, 63, 7, 31, 63};
    static const uint8_t offset1[6] = {1, 2, 12, 6, 18, 13};
    static const uint8_t offset2[6] = {255, 0, 31, 255, 0, 31};
    static const uint8_t channels[3] = {1, 15, 3};
    if (g_stream_open || !bus || !left || left > 11u || !right || right > 11u ||
        left == right) {
        return -1;
    }
    swr_stream_journal_t j;
    memset(&j, 0, sizeof(j));
    j.bus = bus;
    j.devices[0] = left;
    j.devices[1] = right;
    j.original_bank = bus->read(bus->context, 0x104c) & 1u;
    unsigned bank = j.original_bank ^ 1u;
    j.frame_control =
        (uint8_t)(bus->read(bus->context, 0x101c + 0x40 * j.original_bank) & 255u);
    uint8_t devices[2] = {left, right};
    int result = -1;
    int resync = 0;
    for (unsigned side = 0; side < 2u; side++) {
        uint8_t pa = 0, status = 0;
        if (snd_swr_read8(bus, devices[side], 0x3410, &pa) || (pa & 1u) ||
            snd_swr_read8(bus, devices[side], 0x44, &status)) {
            goto out;
        }
        if (((status >> 6) & 1u) != j.original_bank) {
            resync = 1;
        }
    }
    if (resync) {
        /* A previous stream may have left the slave ports on the other
         * SoundWire bank; resynchronize them with the master before
         * programming the next bank. */
        if (snd_swr_switch_bank(bus, (uint8_t)j.original_bank,
                                j.frame_control)) {
            goto out;
        }
        for (unsigned side = 0; side < 2u; side++) {
            uint8_t status = 0;
            if (snd_swr_read8(bus, devices[side], 0x44, &status) ||
                ((status >> 6) & 1u) != j.original_bank) {
                goto out;
            }
        }
    }
    uint32_t frame_reg = 0x101c + 0x40 * bank;
    if (stream_master_write(&j, frame_reg,
                            (bus->read(bus->context, frame_reg) & ~255u) |
                                j.frame_control,
                            1)) {
        goto out;
    }
    for (unsigned n = 0; n < 6u; n++) {
        uint8_t device = devices[n / 3u];
        unsigned port = n % 3u + 1u;
        unsigned ch = channels[n % 3u];
        uint16_t b = (uint16_t)(0x100u * port + 0x10u * bank);
        uint32_t m = 0x100u * n + 0x40u * bank;
        if (stream_slave_write(&j, device, (uint16_t)(0x100u * port + 2u), 15,
                               0) ||
            stream_slave_write(&j, device, b + 0x22, 255, interval[n]) ||
            stream_slave_write(&j, device, b + 0x24, 255, offset1[n]) ||
            stream_slave_write(&j, device, b + 0x20, 255, (uint8_t)ch) ||
            stream_master_write(&j, 0x112c + 0x100u * n, 0, 1) ||
            /* HCTRL is write-only on this controller and reads back as 0. */
            stream_master_write(&j, 0x1134 + m, 0xf0, 0) ||
            (n % 3u == 2u &&
             stream_master_write(&j, 0x1138 + m, 1, 1)) ||
            stream_master_write(&j, 0x1124 + m,
                                ((uint32_t)ch << 24) |
                                    ((uint32_t)offset2[n] << 16) |
                                    ((uint32_t)offset1[n] << 8) |
                                    (uint32_t)interval[n],
                                1)) {
            goto out;
        }
    }
    j.switch_sent = 1;
    if (snd_swr_switch_bank(bus, (uint8_t)bank, j.frame_control)) {
        goto out;
    }
    for (unsigned side = 0; side < 2u; side++) {
        uint8_t status = 0, pa = 0;
        if (snd_swr_read8(bus, devices[side], 0x44, &status) ||
            ((status >> 6) & 1u) != bank ||
            snd_swr_read8(bus, devices[side], 0x3410, &pa) || (pa & 1u)) {
            goto out;
        }
    }
    g_stream = j;
    g_stream_open = 1;
    snd_log("[snd] SoundWire six data ports active bank=%u\n", bank);
    return 0;
out:
    if (stream_restore(&j) == 0) {
        result = -1;
    }
    return result;
}

/* ---- LPASS GPR resource request state machine -------------------------- */

static uint32_t lpass_packet(uint8_t packet[80], unsigned index, int release) {
    const lpass_resource_t *res = &g_resources[index];
    uint32_t payload = res->core ? 20u : (release ? 24u : 36u);
    uint32_t bytes = 40u + payload;
    memset(packet, 0, 80);
    snd_put32(packet, (bytes << 8) | (6u << 4));
    snd_put32(packet + 4, 2u | (3u << 8));
    snd_put32(packet + 8, 2);
    snd_put32(packet + 12, 2);
    snd_put32(packet + 16, g_lp.token);
    snd_put32(packet + 20, release ? LP_RELEASE : LP_REQUEST);
    snd_put32(packet + 36, payload);
    snd_put32(packet + 40, 2);
    snd_put32(packet + 44, res->core ? LP_CORE_PARAM : LP_CLOCK_PARAM);
    snd_put32(packet + 48, payload - 16u);
    if (res->core) {
        snd_put32(packet + 56, res->id);
    } else {
        snd_put32(packet + 56, 1);
        snd_put32(packet + 60, res->id);
        if (!release) {
            snd_put32(packet + 64, 19200000u);
            snd_put32(packet + 68, 1);
        }
    }
    return bytes;
}

void snd_lpass_receive(const uint8_t *packet, uint32_t bytes) {
    if ((g_lp.phase != 1 && g_lp.phase != 4) || !g_lp.waiting ||
        g_lp.response || !packet || bytes < 24u) {
        return;
    }
    uint32_t header = snd_le32(packet);
    uint32_t header_bytes = ((header >> 4) & 15u) * 4u;
    if ((header & 15u) || header_bytes < 24u || header_bytes > bytes ||
        (header >> 8) != bytes) {
        return;
    }
    if ((snd_le32(packet + 4) & SND_GPR_DOMAIN_MASK) != (3u | (2u << 8)) ||
        snd_le32(packet + 8) != 2 || snd_le32(packet + 12) != 2 ||
        snd_le32(packet + 16) != g_lp.token ||
        bytes - header_bytes < 8u) {
        return;
    }
    uint32_t opcode = snd_le32(packet + 20);
    uint32_t status = snd_le32(packet + header_bytes + 4);
    if (opcode != (g_lp.phase == 4 ? LP_RELEASE_RSP : LP_REQUEST_RSP)) {
        if (opcode != SND_BASIC_RSP || !status ||
            snd_le32(packet + header_bytes) !=
                (g_lp.phase == 4 ? LP_RELEASE : LP_REQUEST)) {
            return;
        }
    }
    g_lp.status = status;
    g_lp.response = status ? -1 : 1;
}

static int lpass_map(void) {
    if (g_lp.va) {
        return 0;
    }
    long va = rt_map_device(LP_VA_PA, 0x1000);
    long wsa = rt_map_device(LP_WSA_PA, 0x1000);
    long swr = rt_map_device(LP_SWR_PA, 0x2000);
    long cgcr = rt_map_device(LP_CGCR_PA, 0x1000);
    long pins = rt_map_device(LP_PINS_PA, 0x2000);
    long slew = rt_map_device(LP_SLEW_PA, 0x1000);
    long amp = rt_map_device(LP_AMP_PA, 0x2000);
    if (va <= 0 || wsa <= 0 || swr <= 0 || cgcr <= 0 || pins <= 0 ||
        slew <= 0 || amp <= 0) {
        snd_log("[snd] LPASS map failed\n");
        return -1;
    }
    g_lp.va = (uintptr_t)va;
    g_lp.wsa = (uintptr_t)wsa;
    g_lp.swr = (uintptr_t)swr;
    g_lp.cgcr = (uintptr_t)cgcr;
    g_lp.pins = (uintptr_t)pins;
    g_lp.slew = (uintptr_t)slew;
    g_lp.amp = (uintptr_t)amp;
    return 0;
}

static int lpass_hardware_start(void) {
    if (lpass_map() != 0) {
        return -1;
    }
    snd_checkpoint("LPASS-fsgen");
    lp_update(g_lp.va, 1, 1);
    lp_update(g_lp.va + 4, 3, 3);
    lp_update(g_lp.va + 4, 3, 1);
    lp_update(g_lp.va + 0x80, 2, 2);
    lp_update(g_lp.va + 8, 1, 1);
    lp_update(g_lp.wsa + 0x88, 1, 1);
    lp_update(g_lp.wsa, 1, 1);
    lp_update(g_lp.wsa + 4, 1, 1);
    lp_update(g_lp.wsa + 8, 3, 1);

    uint32_t version = lp_rd(g_lp.swr);
    uint32_t params = lp_rd(g_lp.swr + 0x100);
    snd_log("[snd] SWR version=%x params=%x\n", version, params);
    if (version < 0x01030000u || version >= 0x01070000u ||
        (params & 31u) < 6u || ((params >> 5) & 31u) < 2u) {
        snd_log("[snd] unsupported SoundWire controller\n");
        return -1;
    }
    lp_update(g_lp.wsa + 8, 2, 2);
    lp_update(g_lp.wsa + 8, 2, 0);
    lp_update(g_lp.pins, 0x3ff, 2u << 2);
    lp_update(g_lp.pins + 0x1000, 0x3ff, (2u << 2) | 2u);
    lp_update(g_lp.slew, 3u << 16, 1u << 16);
    for (unsigned i = 0; i < 2u; i++) {
        lp_update(g_lp.amp + 0x1000u * i + 4, 2, 2);
        lp_update(g_lp.amp + 0x1000u * i, 0x3ff, (1u << 9) | (7u << 6));
    }
    snd_delay_ms(5);
    lp_update(g_lp.cgcr + 0xb0, 2, 2);
    snd_delay_us(1000);
    lp_update(g_lp.cgcr + 0xb0, 2, 0);
    lp_update(g_lp.swr + 0x101c, 0xff, 15);
    lp_update(g_lp.swr + 0x500, 1, 1);
    lp_update(g_lp.swr + 0x204, 0x1ffff, 0x1ffff);
    lp_update(g_lp.swr + 0x210, 0xffffffffu, 0);
    lp_update(g_lp.swr + 0x1048, 0x3e0000, 0x3e0000);
    lp_update(g_lp.swr + 0x1044, 2, 2);
    lp_update(g_lp.swr + 0x314, 0x80000007u,
              version >= 0x01050001u ? 0x80000007u : 7u);
    lp_update(g_lp.swr + 4, 3, 1);
    lp_update(g_lp.swr + 4, 3, 2);
    lp_update(g_lp.swr + 4, 3, 3);
    return g_lp.result ? -1 : 0;
}

static void lpass_enumerate(void) {
    uint32_t status = lp_rd(g_lp.swr + 0x1090);
    for (unsigned dev = 1; dev <= 11u; dev++) {
        uint32_t state = (status >> (dev * 2u)) & 3u;
        if (state != 1u && state != 2u) {
            continue;
        }
        uint32_t a = lp_rd(g_lp.swr + 0x530u + 8u * dev);
        uint32_t b = lp_rd(g_lp.swr + 0x534u + 8u * dev);
        uint64_t id = ((uint64_t)__builtin_bswap32(a) << 16) |
                      ((uint64_t)(b & 255u) << 8) | ((b >> 8) & 255u);
        unsigned unique = (unsigned)((id >> 40) & 15u);
        if (((id >> 24) & 0xffffu) != 0x217u ||
            ((id >> 8) & 0xffffu) != 0x202u || (id & 255u) ||
            (unique != 1u && unique != 2u)) {
            continue;
        }
        if (!(g_lp.found & (1u << unique))) {
            snd_log("[snd] WSA883x %s dev=%u id=%llx\n",
                    unique == 1u ? "left" : "right", dev,
                    (unsigned long long)id);
        }
        g_lp.found |= 1u << unique;
        g_lp.devices[unique] = (uint8_t)dev;
    }
}

static int lpass_codec_probe(void) {
    g_lp.bus.context = 0;
    g_lp.bus.read = lp_swr_rd;
    g_lp.bus.write = lp_swr_wr;
    g_lp.bus.write_depth = (uint8_t)((lp_rd(g_lp.swr + 0x100) >> 10) & 31u);
    g_lp.bus.read_id = 0;
    g_lp.bus.write_id = 0;
    for (unsigned side = 1; side <= 2u; side++) {
        uint8_t revision = 0, variant = 0, pa = 0;
        if (snd_swr_read8(&g_lp.bus, g_lp.devices[side], 0x3401,
                          &revision) ||
            snd_swr_read8(&g_lp.bus, g_lp.devices[side], 0x3580, &variant) ||
            snd_swr_read8(&g_lp.bus, g_lp.devices[side], 0x3410, &pa)) {
            snd_log("[snd] WSA register read failed side=%u dev=%u\n", side,
                    g_lp.devices[side]);
            return -1;
        }
        snd_log("[snd] WSA883x side=%u dev=%u rev=%u variant=%u pa=%x\n", side,
                g_lp.devices[side], revision, variant & 15u, pa);
        if (pa & 1u) {
            return -1;
        }
    }
    g_lp.macro.context = 0;
    g_lp.macro.read = lp_macro_rd;
    g_lp.macro.write = lp_macro_wr;
    return 0;
}

static void lpass_begin_release(int result) {
    if (!g_lp.result || result < 0) {
        g_lp.result = result;
    }
    if (g_lp.saved_count) {
        lp_restore();
    }
    g_lp.phase = 4;
    g_lp.waiting = 0;
    g_lp.prepared = 0;
    g_lp.release_cursor = LP_RESOURCE_COUNT;
}

int snd_lpass_begin(void) {
    if (g_lp.phase) {
        return -1;
    }
    memset(&g_lp, 0, sizeof(g_lp));
    g_lp.phase = 1;
    g_lp.token = 0x100;
    return 0;
}

int snd_lpass_poll(void) {
    if (g_lp.phase == 6) {
        return 0;
    }
    if (g_lp.phase == 5) {
        return g_lp.result;
    }
    if (g_lp.phase <= 0) {
        return -1;
    }
    uint64_t now = snd_now_ms();
    if (g_lp.phase == 2) {
        if (lpass_hardware_start() != 0) {
            lpass_begin_release(-1);
            return 1;
        }
        g_lp.phase = 3;
        g_lp.deadline = now + 1000u;
        return 1;
    }
    if (g_lp.phase == 3) {
        lpass_enumerate();
        if ((lp_rd(g_lp.swr + 0x14) & 1u) && g_lp.found == 6u) {
            int result = lpass_codec_probe();
            if (!result) {
                if (stream_configure(&g_lp.bus, g_lp.devices[1],
                                     g_lp.devices[2]) != 0) {
                    result = -1;
                } else if (wsa_open(&g_lp.bus, &g_lp.macro, g_lp.devices[1],
                                    g_lp.devices[2]) != 0) {
                    result = -1;
                }
            }
            if (!result) {
                g_lp.phase = 6;
                snd_log("[snd] LPASS/SoundWire/WSA held\n");
                return 0;
            }
            lpass_begin_release(-1);
        } else if (now >= g_lp.deadline) {
            snd_log("[snd] SoundWire enum timeout found=%x\n", g_lp.found);
            lpass_begin_release(-1);
        }
        return 1;
    }
    int release = g_lp.phase == 4;
    if (g_lp.waiting) {
        if (!g_lp.response && now < g_lp.deadline) {
            return 1;
        }
        if (!g_lp.response) {
            if (!g_resources[g_lp.last].optional || release) {
                snd_log("[snd] PRM timeout token=%u\n", g_lp.token);
                g_lp.phase = -1;
                return -1;
            }
            snd_log("[snd] optional PRM %s timeout\n",
                    g_resources[g_lp.last].name);
            g_lp.waiting = 0;
            g_lp.prepared = 0;
            g_lp.token++;
        } else {
            snd_log("[snd] PRM %s %s token=%u status=%x\n",
                    release ? "release" : "request",
                    g_resources[g_lp.last].name, g_lp.token, g_lp.status);
            g_lp.waiting = 0;
            g_lp.prepared = 0;
            g_lp.token++;
            if (g_lp.response < 0) {
                if (release) {
                    snd_log("[snd] PRM release rejected; votes retained\n");
                    g_lp.phase = -1;
                    return -1;
                }
                if (g_resources[g_lp.last].optional) {
                    snd_log("[snd] optional PRM %s rejected\n",
                            g_resources[g_lp.last].name);
                } else {
                    lpass_begin_release(-1);
                    return 1;
                }
            } else if (release) {
                g_lp.held &= ~(1u << g_lp.last);
                g_lp.acquired--;
            } else {
                g_lp.held |= 1u << g_lp.last;
                g_lp.acquired++;
            }
        }
    }
    unsigned index;
    if (g_lp.prepared) {
        index = g_lp.last;
    } else {
        if (!release && g_lp.cursor >= LP_RESOURCE_COUNT) {
            g_lp.phase = 2;
            return 1;
        }
        if (release && !g_lp.acquired) {
            snd_log("[snd] LPASS probe result=%d; votes released\n",
                    g_lp.result);
            g_lp.phase = 5;
            return g_lp.result;
        }
        if (release) {
            while (g_lp.release_cursor &&
                   !(g_lp.held & (1u << (g_lp.release_cursor - 1u)))) {
                g_lp.release_cursor--;
            }
            if (!g_lp.release_cursor) {
                g_lp.phase = -1;
                return -1;
            }
            index = g_lp.release_cursor - 1u;
        } else {
            index = g_lp.cursor++;
        }
        g_lp.prepared = 1;
        g_lp.last = index;
        g_lp.deadline = now + 3000u;
    }
    uint8_t packet[80];
    uint32_t bytes = lpass_packet(packet, index, release);
    int rc = snd_transport_send(0, packet, bytes);
    if (rc < 0) {
        g_lp.phase = -1;
        return -1;
    }
    if (rc > 0) {
        if (now < g_lp.deadline) {
            return 1;
        }
        if (!release && g_resources[index].optional) {
            snd_log("[snd] optional PRM %s TX timeout\n",
                    g_resources[index].name);
            g_lp.prepared = 0;
            return 1;
        }
        if (!release) {
            lpass_begin_release(-1);
            return 1;
        }
        g_lp.phase = -1;
        return -1;
    }
    g_lp.waiting = 1;
    g_lp.response = 0;
    return 1;
}

int snd_lpass_close(void) {
    if (g_wsa.opened) {
        (void)snd_lpass_enable(0);
    }
    return 0;
}
