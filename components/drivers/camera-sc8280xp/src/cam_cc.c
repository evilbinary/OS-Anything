/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP CAMCC PLL/GDSC/RCG/branch bring-up for HI846 -> CSIPHY3 -> CSID3
 * -> VFE3 RDI0.
 */

#include "cam_internal.h"

#define RCG_CMD 0x0u
#define RCG_CFG 0x4u
#define RCG_M 0x8u
#define RCG_N 0xcu
#define RCG_D 0x10u
#define CMD_UPDATE (1u << 0)
#define CMD_ROOT_EN (1u << 1)
#define CMD_ROOT_OFF (1u << 31)
#define CFG_MODE_DUAL_EDGE (2u << 12)

#define BRANCH_EN (1u << 0)
#define BRANCH_OFF (1u << 31)
#define BRANCH_FSM_SHIFT 28u
#define BRANCH_FSM_ON 2u

#define GDSC_SW_COLLAPSE (1u << 0)
#define GDSC_RETAIN_PERIPH (1u << 13)
#define GDSC_RETAIN_MEM (1u << 14)
#define GDSC_RETAIN_FF (1u << 11)
#define GDSC_PWR_ON (1u << 31)

#define PLL_OUTCTRL (1u << 0)
#define PLL_BYPASSNL (1u << 1)
#define PLL_RESET_N (1u << 2)
#define PLL_VOTE_FSM_ENA (1u << 20)
#define PLL_RUN 1u
#define PLL_STANDBY 0u
#define PLL_LOCK_DET (1u << 31)
#define LUCID_OUT_MASK 7u
#define LUCID_ENABLE_VOTE_RUN (1u << 21)
#define ZONDA_OUT_MASK 0xfu
#define TRION_CAL_VAL 0x44u

#define GCC_CAMERA_AHB 0x26004u
#define GCC_CAMERA_HF_AXI 0x26010u
#define GCC_CAMERA_SF_AXI 0x26014u
#define GDSC_TITAN_TOP 0xc1bcu
#define GDSC_IFE3 0xf070u
#define PLL0_OFF 0x0000u
#define PLL2_OFF 0x2000u
#define PLL6_OFF 0x11000u
#define RCG_CAMNOC_AXI 0xc170u
#define RCG_SLOW_AHB 0x7058u
#define RCG_CSI3PHYTIMER 0x6074u
#define RCG_IFE3_CSID 0xf0a8u
#define RCG_IFE3 0xf07cu
#define RCG_CPHY_RX 0xa064u
#define RCG_MCLK3 0x5064u
#define BR_CAMNOC_AXI 0xc18cu
#define BR_CPAS_AHB 0xc168u
#define BR_CSIPHY3 0x6090u
#define BR_CSI3PHYTIMER 0x608cu
#define BR_IFE3 0xf094u
#define BR_IFE3_AXI 0xf0d4u
#define BR_IFE3_CPHY_RX 0xf0d0u
#define BR_IFE3_CSID 0xf0c0u
#define BR_MCLK3 0x507cu

static uint32_t cc_rd(uint32_t off) { return cam_rd(g_camcc_va, off); }
static void cc_wr(uint32_t off, uint32_t v) { cam_wr(g_camcc_va, off, v); }
static void cc_set(uint32_t off, uint32_t mask, uint32_t val) {
    cc_wr(off, (cc_rd(off) & ~mask) | (val & mask));
}

static int wait_mask(uint32_t off, uint32_t mask, uint32_t want,
                     unsigned tries) {
    for (unsigned i = 0; i < tries; i++) {
        if ((cc_rd(off) & mask) == want) {
            return 0;
        }
        cam_delay_us(10);
    }
    return -1;
}

static int branch_enable(uint32_t reg) {
    cc_set(reg, BRANCH_EN, BRANCH_EN);
    for (unsigned i = 0; i < 1000u; i++) {
        uint32_t v = cc_rd(reg);
        if (!(v & BRANCH_OFF) ||
            ((v >> BRANCH_FSM_SHIFT) & 7u) == BRANCH_FSM_ON) {
            return 0;
        }
        cam_delay_us(10);
    }
    cam_log("[camera] camcc branch %x stuck=%x\n", reg, cc_rd(reg));
    return -1;
}

static int gdsc_power_on(uint32_t gdscr) {
    cc_set(gdscr, 0xfff000u, (2u << 20) | (2u << 16) | (0xfu << 12));
    cc_set(gdscr, GDSC_SW_COLLAPSE, 0);
    cam_delay_us(10);
    if (wait_mask(gdscr, GDSC_PWR_ON, GDSC_PWR_ON, 1000u) != 0) {
        cam_log("[camera] camcc gdsc %x did not power on (%x)\n", gdscr,
                cc_rd(gdscr));
        return -1;
    }
    cc_set(gdscr, GDSC_RETAIN_MEM | GDSC_RETAIN_PERIPH,
           GDSC_RETAIN_MEM | GDSC_RETAIN_PERIPH);
    cam_delay_us(10);
    cc_set(gdscr, GDSC_RETAIN_FF, GDSC_RETAIN_FF);
    return 0;
}

static int rcg_enable(uint32_t cmd, uint32_t cfg, int has_mnd, uint32_t m,
                      uint32_t n, uint32_t d) {
    cc_set(cmd, CMD_ROOT_EN, CMD_ROOT_EN);
    if (wait_mask(cmd, CMD_ROOT_OFF, 0, 1000u) != 0) {
        cam_log("[camera] camcc rcg %x root off stuck=%x\n", cmd, cc_rd(cmd));
        return -1;
    }
    if (has_mnd) {
        cc_wr(cmd + RCG_M, m & 0xffu);
        cc_wr(cmd + RCG_N, n & 0xffu);
        cc_wr(cmd + RCG_D, d & 0xffu);
    }
    cc_wr(cmd + RCG_CFG, cfg);
    cc_set(cmd, CMD_UPDATE, CMD_UPDATE);
    if (wait_mask(cmd, CMD_UPDATE, 0, 10000u) != 0) {
        cam_log("[camera] camcc rcg %x update timeout cmd=%x cfg=%x\n", cmd,
                cc_rd(cmd), cc_rd(cmd + RCG_CFG));
        return -1;
    }
    return 0;
}

static int pll_lucid_enable(uint32_t off, uint32_t l, uint32_t alpha,
                            uint32_t user_ctl, uint32_t config_ctl) {
    uint32_t mode = off, opmode = off + 0x38, user = off + 0x0c;
    if ((cc_rd(opmode) & PLL_RUN) && (cc_rd(mode) & PLL_OUTCTRL)) {
        return 0;
    }
    cc_wr(off + 0x04, l);
    cc_wr(off + 0x08, TRION_CAL_VAL);
    cc_wr(off + 0x40, alpha);
    cc_wr(off + 0x18, config_ctl);
    cc_wr(off + 0x1c, 0x00002261u);
    cc_wr(off + 0x20, 0x2a9a699cu);
    cc_wr(off + 0x24, 0);
    cc_wr(off + 0x28, 0);
    cc_wr(off + 0x2c, 0x01800000u);
    cc_wr(off + 0x0c, user_ctl);
    cc_wr(off + 0x10, 0x00000805u);
    cc_wr(off + 0x14, 0);
    if (cc_rd(user) & LUCID_ENABLE_VOTE_RUN) {
        cc_wr(opmode, PLL_RUN);
        return wait_mask(mode, PLL_LOCK_DET, PLL_LOCK_DET, 10000u);
    }
    cc_set(mode, PLL_OUTCTRL, 0);
    cc_wr(opmode, PLL_STANDBY);
    cc_set(mode, PLL_RESET_N, PLL_RESET_N);
    cam_delay_us(1);
    cc_wr(opmode, PLL_RUN);
    if (wait_mask(mode, PLL_LOCK_DET, PLL_LOCK_DET, 10000u) != 0) {
        cam_log("[camera] lucid pll %x lock timeout mode=%x user=%x\n", off,
                cc_rd(mode), cc_rd(user));
        return -1;
    }
    cc_set(user, LUCID_OUT_MASK, LUCID_OUT_MASK);
    cc_set(mode, PLL_OUTCTRL, PLL_OUTCTRL);
    return 0;
}

static int pll_zonda_enable(uint32_t off, uint32_t l, uint32_t alpha) {
    uint32_t mode = off, opmode = off + 0x28, user = off + 0x0c;
    if ((cc_rd(opmode) & PLL_RUN) && (cc_rd(mode) & PLL_OUTCTRL)) {
        return 0;
    }
    cc_wr(off + 0x04, l);
    cc_wr(off + 0x08, alpha);
    cc_wr(off + 0x10, 0x08200800u);
    cc_wr(off + 0x14, 0x05028011u);
    cc_wr(off + 0x18, 0x08000000u);
    cc_wr(off + 0x0c, 0);
    cc_wr(off + 0x1c, 0);
    cc_wr(off + 0x20, 0);
    cc_wr(off + 0x24, 0);
    if (cc_rd(mode) & PLL_VOTE_FSM_ENA) {
        cc_wr(opmode, PLL_RUN);
        return wait_mask(mode, PLL_LOCK_DET, PLL_LOCK_DET, 10000u);
    }
    cc_set(mode, PLL_BYPASSNL, PLL_BYPASSNL);
    cam_delay_us(1);
    cc_set(mode, PLL_RESET_N, PLL_RESET_N);
    cc_wr(opmode, PLL_RUN);
    if (wait_mask(mode, PLL_LOCK_DET, PLL_LOCK_DET, 10000u) != 0) {
        cam_log("[camera] zonda pll %x lock timeout status=%x\n", off,
                cc_rd(off + 0x38));
        return -1;
    }
    cc_set(user, ZONDA_OUT_MASK, ZONDA_OUT_MASK);
    cc_set(mode, PLL_OUTCTRL, PLL_OUTCTRL);
    return 0;
}

int camcc_init(void) {
    cam_wr(g_gcc_va, GCC_CAMERA_AHB,
           cam_rd(g_gcc_va, GCC_CAMERA_AHB) | BRANCH_EN);
    cam_wr(g_gcc_va, GCC_CAMERA_HF_AXI,
           cam_rd(g_gcc_va, GCC_CAMERA_HF_AXI) | BRANCH_EN);
    cam_wr(g_gcc_va, GCC_CAMERA_SF_AXI,
           cam_rd(g_gcc_va, GCC_CAMERA_SF_AXI) | BRANCH_EN);
    cam_mb();
    cam_delay_us(10);
    cc_set(0xc1e4u, BRANCH_EN, BRANCH_EN);
    cam_delay_us(10);
    if (gdsc_power_on(GDSC_TITAN_TOP) != 0) {
        return -1;
    }
    if (pll_lucid_enable(PLL0_OFF, 0x3eu, 0x8000u, 0x00003100u, 0x20485699u) !=
        0) {
        cam_log("[camera] PLL0 failed\n");
        return -2;
    }
    if (pll_lucid_enable(PLL6_OFF, 0x29u, 0xaaaau, 0x00000100u, 0x20486699u) !=
        0) {
        cam_log("[camera] PLL6 failed\n");
        return -3;
    }
    if (pll_zonda_enable(PLL2_OFF, 0x32u, 0) != 0) {
        cam_log("[camera] PLL2 failed\n");
        return -4;
    }
    if (gdsc_power_on(GDSC_IFE3) != 0) {
        return -7;
    }
    if (rcg_enable(RCG_SLOW_AHB, 1u, 0, 0, 0, 0) ||
        rcg_enable(RCG_CAMNOC_AXI, (3u << 8) | 1u, 0, 0, 0, 0) ||
        rcg_enable(RCG_CSI3PHYTIMER, (2u << 8) | 3u, 0, 0, 0, 0) ||
        rcg_enable(RCG_CPHY_RX, (3u << 8) | 1u, 0, 0, 0, 0) ||
        rcg_enable(RCG_IFE3_CSID, (3u << 8) | 1u, 0, 0, 0, 0) ||
        rcg_enable(RCG_IFE3, (6u << 8) | 1u, 0, 0, 0, 0)) {
        return -5;
    }
    if (rcg_enable(RCG_MCLK3, (5u << 8) | 19u | CFG_MODE_DUAL_EDGE, 1, 1u,
                   0xfcu, 0xfbu) != 0) {
        return -6;
    }
    if (branch_enable(BR_CPAS_AHB) || branch_enable(BR_CAMNOC_AXI) ||
        branch_enable(BR_CSIPHY3) || branch_enable(BR_CSI3PHYTIMER) ||
        branch_enable(BR_IFE3_CSID) || branch_enable(BR_IFE3_CPHY_RX) ||
        branch_enable(BR_IFE3) || branch_enable(BR_IFE3_AXI) ||
        branch_enable(BR_MCLK3)) {
        return -8;
    }
    cam_mb();
    cam_log("[camera] CAMCC clocks up\n");
    return 0;
}
