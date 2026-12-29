/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP CSIPHY3 -> CSID3 -> VFE3 RDI0 capture path for HI846 RAW10.
 */

#include "cam_internal.h"

#define CSIPHY_CMN_CTRL(n) (0x800u + 0x4u * (n))
#define CSIPHY_CMN_CLK_ENABLE (1u << 7)

typedef struct {
    uint16_t addr;
    uint8_t data;
    uint8_t type;
} csiphy_reg_t;

#define CSIPHY_DEFAULT 0u
#define CSIPHY_SETTLE 2u
#define CSIPHY_DNP 4u

static const csiphy_reg_t g_csiphy_lane[] = {
    {0x0004,0x0c,0},{0x002c,0x01,0},{0x0034,0x0f,0},{0x001c,0x0a,0},
    {0x0014,0x60,0},{0x0028,0x00,4},{0x003c,0xb8,0},{0x0000,0x90,0},
    {0x0008,0x0e,2},{0x000c,0x00,4},{0x0010,0x52,0},{0x0038,0xfe,0},
    {0x0060,0x00,0},{0x0064,0x7f,0},
    {0x0704,0x0c,0},{0x072c,0x01,0},{0x0734,0x0f,0},{0x071c,0x0a,0},
    {0x0714,0x60,0},{0x0728,0x04,0},{0x073c,0xb8,0},{0x0700,0x80,0},
    {0x0708,0x0e,2},{0x070c,0xa5,0},{0x0710,0x52,0},{0x0738,0x1f,0},
    {0x0760,0x00,0},{0x0764,0x7f,0},
    {0x0204,0x0c,0},{0x022c,0x01,0},{0x0234,0x0f,0},{0x021c,0x0a,0},
    {0x0214,0x60,0},{0x0228,0x00,4},{0x023c,0xb8,0},{0x0200,0x90,0},
    {0x0208,0x0e,2},{0x020c,0x00,4},{0x0210,0x52,0},{0x0238,0xfe,0},
    {0x0260,0x00,0},{0x0264,0x7f,0},
    {0x0404,0x0c,0},{0x042c,0x01,0},{0x0434,0x0f,0},{0x041c,0x0a,0},
    {0x0414,0x60,0},{0x0428,0x00,4},{0x043c,0xb8,0},{0x0400,0x90,0},
    {0x0408,0x0e,2},{0x040c,0x00,4},{0x0410,0x52,0},{0x0438,0xfe,0},
    {0x0460,0x00,0},{0x0464,0x7f,0},
    {0x0604,0x0c,0},{0x062c,0x01,0},{0x0634,0x0f,0},{0x061c,0x0a,0},
    {0x0614,0x60,0},{0x0628,0x00,4},{0x063c,0xb8,0},{0x0600,0x90,0},
    {0x0608,0x0e,2},{0x060c,0x00,4},{0x0610,0x52,0},{0x0638,0xfe,0},
    {0x0660,0x00,0},{0x0664,0x7f,0},
};

#define CSID_RST_STROBES 0x10u
#define CSID_RX_IRQ_STATUS 0x20u
#define CSID_RDI_IRQ_STATUS(n) (0x40u + 0x10u * (n))
#define CSID_TOP_IRQ_STATUS 0x70u
#define CSID_TOP_IRQ_MASK 0x74u
#define CSID_TOP_IRQ_CLEAR 0x78u
#define CSID_IRQ_CMD 0x80u
#define CSID_RX_CFG0 0x100u
#define CSID_RX_CFG1 0x104u
#define CSID_RDI_CFG0(n) (0x300u + 0x100u * (n))
#define CSID_RDI_CFG1(n) (0x304u + 0x100u * (n))
#define CSID_RDI_CTRL(n) (0x308u + 0x100u * (n))
#define CSID_RDI_FRM_DROP_PATTERN(n) (0x30cu + 0x100u * (n))
#define CSID_RDI_FRM_DROP_PERIOD(n) (0x310u + 0x100u * (n))
#define CSID_RDI_IRQ_SUBSAMPLE_PATTERN(n) (0x314u + 0x100u * (n))
#define CSID_RDI_IRQ_SUBSAMPLE_PERIOD(n) (0x318u + 0x100u * (n))
#define CSID_RDI_RPP_PIX_DROP_PATTERN(n) (0x324u + 0x100u * (n))
#define CSID_RDI_RPP_PIX_DROP_PERIOD(n) (0x328u + 0x100u * (n))
#define CSID_RDI_RPP_LINE_DROP_PATTERN(n) (0x32cu + 0x100u * (n))
#define CSID_RDI_RPP_LINE_DROP_PERIOD(n) (0x330u + 0x100u * (n))

#define VFE_GLOBAL_RESET_CMD 0x018u
#define VFE_IRQ_CMD 0x058u
#define VFE_IRQ_MASK_0 0x05cu
#define VFE_IRQ_MASK_1 0x060u
#define VFE_IRQ_CLEAR_0 0x064u
#define VFE_IRQ_CLEAR_1 0x068u
#define VFE_IRQ_STATUS_0 0x06cu
#define VFE_IRQ_STATUS_1 0x070u
#define VFE_VIOLATION_STATUS 0x07cu
#define VFE_REG_UPDATE_CMD 0x4acu
#define VFE_BUS_IRQ_MASK(n) (0x2044u + 0x4u * (n))
#define VFE_BUS_IRQ_CLEAR(n) (0x2050u + 0x4u * (n))
#define VFE_BUS_IRQ_STATUS(n) (0x205cu + 0x4u * (n))
#define VFE_BUS_IRQ_CLEAR_GLOBAL 0x2068u
#define VFE_BUS_WM_DEBUG_STATUS_CFG 0x226cu
#define VFE_BUS_WM_ADDR_SYNC_FRAME_HEADER 0x2080u
#define VFE_BUS_WM_ADDR_SYNC_NO_SYNC 0x2084u
#define VFE_BUS_WM_CGC_OVERRIDE 0x200cu
#define VFE_BUS_WM_TEST_BUS_CTRL 0x211cu
#define VFE_BUS_WM_CFG(n) (0x2208u + 0x100u * (n))
#define VFE_BUS_WM_IMAGE_ADDR(n) (0x2214u + 0x100u * (n))
#define VFE_BUS_WM_BUFFER_WIDTH_CFG(n) (0x221cu + 0x100u * (n))
#define VFE_BUS_WM_BUFFER_HEIGHT_CFG(n) (0x2220u + 0x100u * (n))
#define VFE_BUS_WM_PACKER_CFG(n) (0x2224u + 0x100u * (n))
#define VFE_BUS_WM_STRIDE(n) (0x2228u + 0x100u * (n))
#define VFE_BUS_WM_FRAME_INC(n) (0x2258u + 0x100u * (n))
#define VFE_BUS_WM_BURST_LIMIT(n) (0x225cu + 0x100u * (n))

#define VFE_RESET_ACK (1u << 31)
#define VFE_WM_CFG_EN (1u << 0)
#define VFE_WM_CFG_MODE_MIPI_RAW (1u << 1)
#define VFE_BUS_WM_BUF_DONE(n) (1u << (n))
#define VFE_REG_UPDATE_RDI(n) (1u << ((n) + 1u))

static uint32_t phy_rd(uint32_t off) { return cam_rd(g_csiphy_va, off); }
static void phy_wr(uint32_t off, uint32_t v) { cam_wr(g_csiphy_va, off, v); }
static uint32_t csid_rd(uint32_t off) { return cam_rd(g_csid_va, off); }
static void csid_wr(uint32_t off, uint32_t v) { cam_wr(g_csid_va, off, v); }
static uint32_t vfe_rd(uint32_t off) { return cam_rd(g_vfe_va, off); }
static void vfe_wr(uint32_t off, uint32_t v) { cam_wr(g_vfe_va, off, v); }

static uint8_t settle_cnt_calc(uint32_t link_freq, uint32_t timer_clk) {
    if (!link_freq) {
        return 0;
    }
    uint64_t ui = 1000000000000ULL / link_freq / 2ULL;
    uint64_t t_hs = 85000ULL + 6ULL * ui;
    uint64_t period = 1000000000000ULL / timer_clk;
    uint64_t cnt = t_hs / period;
    return cnt > 6u ? (uint8_t)(cnt - 6u) : 0;
}

int camss_csiphy3_init(uint32_t link_freq) {
    uint8_t settle = settle_cnt_calc(link_freq, 300000000u);
    phy_wr(CSIPHY_CMN_CTRL(5),
           CSIPHY_CMN_CLK_ENABLE | (1u << 0) | (1u << 2) | (1u << 4) |
               (1u << 6));
    phy_wr(CSIPHY_CMN_CTRL(6), 1u);
    phy_wr(CSIPHY_CMN_CTRL(7), 2u);
    phy_wr(CSIPHY_CMN_CTRL(0), 0);
    for (unsigned i = 0; i < sizeof(g_csiphy_lane) / sizeof(g_csiphy_lane[0]);
         i++) {
        const csiphy_reg_t *r = &g_csiphy_lane[i];
        if (r->type == CSIPHY_DNP) {
            continue;
        }
        phy_wr(r->addr, r->type == CSIPHY_SETTLE ? settle : r->data);
    }
    for (unsigned i = 11; i < 22u; i++) {
        phy_wr(CSIPHY_CMN_CTRL(i), 0);
    }
    cam_mb();
    cam_log("[camera] csiphy3 ready settle=%u link=%u\n", settle, link_freq);
    return 0;
}

int camss_csid3_init(void) {
    csid_wr(CSID_TOP_IRQ_CLEAR, 1);
    csid_wr(CSID_IRQ_CMD, 1);
    csid_wr(CSID_TOP_IRQ_MASK, 1);
    csid_wr(CSID_IRQ_CMD, 1);
    csid_wr(CSID_RST_STROBES, 0x1e);
    int ok = 0;
    for (unsigned i = 0; i < 1000u; i++) {
        if (csid_rd(CSID_TOP_IRQ_STATUS) & 1u) {
            ok = 1;
            break;
        }
        cam_delay_us(10);
    }
    csid_wr(CSID_TOP_IRQ_CLEAR, 1);
    csid_wr(CSID_IRQ_CMD, 1u);
    if (!ok) {
        cam_log("[camera] csid3 reset timeout\n");
        return -1;
    }
    csid_wr(CSID_RX_CFG0, (4u - 1u) | (0x3210u << 4) | (3u << 20));
    csid_wr(CSID_RX_CFG1, (1u << 0) | (1u << 6));
    csid_wr(CSID_RDI_CFG0(0),
            (1u << 0) | (1u << 1) | (1u << 2) | (0xfu << 12) | (0x2bu << 16));
    csid_wr(CSID_RDI_CFG1(0), 2u);
    csid_wr(CSID_RDI_FRM_DROP_PERIOD(0), 1);
    csid_wr(CSID_RDI_FRM_DROP_PATTERN(0), 0);
    csid_wr(CSID_RDI_IRQ_SUBSAMPLE_PERIOD(0), 1);
    csid_wr(CSID_RDI_IRQ_SUBSAMPLE_PATTERN(0), 0);
    csid_wr(CSID_RDI_RPP_PIX_DROP_PERIOD(0), 1);
    csid_wr(CSID_RDI_RPP_PIX_DROP_PATTERN(0), 0);
    csid_wr(CSID_RDI_RPP_LINE_DROP_PERIOD(0), 1);
    csid_wr(CSID_RDI_RPP_LINE_DROP_PATTERN(0), 0);
    csid_wr(CSID_RDI_CTRL(0), 0);
    cam_mb();
    return 0;
}

void camss_csid3_rdi_enable(void) {
    csid_wr(CSID_RDI_CFG0(0), csid_rd(CSID_RDI_CFG0(0)) | (1u << 31));
    csid_wr(CSID_RDI_CTRL(0), 1u);
    cam_mb();
}

int camss_vfe3_init(void) {
    vfe_wr(VFE_IRQ_MASK_0, VFE_RESET_ACK);
    cam_mb();
    vfe_wr(VFE_GLOBAL_RESET_CMD, 0x3fffu);
    int ok = 0;
    for (unsigned i = 0; i < 1000u; i++) {
        if (vfe_rd(VFE_IRQ_STATUS_0) & VFE_RESET_ACK) {
            ok = 1;
            break;
        }
        cam_delay_us(10);
    }
    vfe_wr(VFE_IRQ_CLEAR_0, vfe_rd(VFE_IRQ_STATUS_0));
    vfe_wr(VFE_IRQ_CMD, 1u);
    if (!ok) {
        cam_log("[camera] vfe3 reset timeout\n");
        return -1;
    }
    vfe_wr(VFE_IRQ_MASK_0, ~0u);
    vfe_wr(VFE_IRQ_MASK_1, ~0u);
    vfe_wr(VFE_BUS_IRQ_MASK(0), ~0u);
    vfe_wr(VFE_BUS_IRQ_MASK(1), ~0u);
    vfe_wr(VFE_BUS_IRQ_MASK(2), ~0u);
    vfe_wr(VFE_BUS_WM_DEBUG_STATUS_CFG, (1u << 1) | (1u << 7));
    vfe_wr(VFE_BUS_WM_ADDR_SYNC_FRAME_HEADER, 0);
    vfe_wr(VFE_BUS_WM_CGC_OVERRIDE, 0xfffffu);
    vfe_wr(VFE_BUS_WM_TEST_BUS_CTRL, 0);
    vfe_wr(VFE_BUS_WM_ADDR_SYNC_NO_SYNC, 0xffffffu);
    vfe_wr(VFE_BUS_WM_BURST_LIMIT(0), 0xfu);
    vfe_wr(VFE_BUS_WM_BUFFER_WIDTH_CFG(0), 0xff01u);
    vfe_wr(VFE_BUS_WM_BUFFER_HEIGHT_CFG(0), 0);
    vfe_wr(VFE_BUS_WM_PACKER_CFG(0), 0);
    vfe_wr(VFE_BUS_WM_STRIDE(0), 0xff01u);
    vfe_wr(VFE_BUS_WM_CFG(0), VFE_WM_CFG_EN | VFE_WM_CFG_MODE_MIPI_RAW);
    cam_mb();
    return 0;
}

void camss_vfe3_arm(uint64_t iova, uint32_t stride, uint32_t height) {
    vfe_wr(VFE_BUS_WM_IMAGE_ADDR(0), (uint32_t)iova);
    vfe_wr(VFE_BUS_WM_FRAME_INC(0), stride * height);
    cam_mb();
    vfe_wr(VFE_REG_UPDATE_CMD, VFE_REG_UPDATE_RDI(0));
    cam_mb();
}

static void camss_dump_status(void) {
    hi846_dump_stream();
    cam_log("[camera] csid rx_irq=%x cfg0=%x rdi_cfg0=%x rdi_ctrl=%x top=%x\n",
            csid_rd(CSID_RX_IRQ_STATUS), csid_rd(CSID_RX_CFG0),
            csid_rd(CSID_RDI_CFG0(0)), csid_rd(CSID_RDI_CTRL(0)),
            csid_rd(CSID_TOP_IRQ_STATUS));
    cam_log("[camera] vfe irq0=%x irq1=%x bus0=%x bus1=%x viol=%x wm=%x "
            "img=%x\n",
            vfe_rd(VFE_IRQ_STATUS_0), vfe_rd(VFE_IRQ_STATUS_1),
            vfe_rd(VFE_BUS_IRQ_STATUS(0)), vfe_rd(VFE_BUS_IRQ_STATUS(1)),
            vfe_rd(VFE_VIOLATION_STATUS), vfe_rd(VFE_BUS_WM_CFG(0)),
            vfe_rd(VFE_BUS_WM_IMAGE_ADDR(0)));
    cam_smmu_dump_fault();
}

int camss_vfe3_wait_frame(uint32_t timeout_ms) {
    static int dumped;
    uint64_t deadline = cam_now_ms() + timeout_ms;
    for (;;) {
        uint32_t bus1 = vfe_rd(VFE_BUS_IRQ_STATUS(1));
        if (bus1 & VFE_BUS_WM_BUF_DONE(0)) {
            vfe_wr(VFE_BUS_IRQ_CLEAR(1), bus1);
            vfe_wr(VFE_BUS_IRQ_CLEAR_GLOBAL, 1);
            vfe_wr(VFE_IRQ_CLEAR_0, vfe_rd(VFE_IRQ_STATUS_0));
            vfe_wr(VFE_IRQ_CLEAR_1, vfe_rd(VFE_IRQ_STATUS_1));
            vfe_wr(VFE_IRQ_CMD, 1u);
            cam_mb();
            return 1;
        }
        if (cam_now_ms() >= deadline) {
            if (!dumped) {
                dumped = 1;
                camss_dump_status();
            }
            return 0;
        }
        cam_delay_us(200);
    }
}
