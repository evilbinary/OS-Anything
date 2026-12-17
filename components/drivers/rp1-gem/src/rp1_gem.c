/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Raspberry Pi 5 / RP1 Cadence GEM Ethernet driver.
 *
 * RP1 is behind BCM2712 PCIe2.  The board layer programs the PCIe2 outbound
 * window (CPU 0x1F00000000 -> PCIe 0), the downstream bus and the RP1 BARs,
 * and the boot MMU maps the 0x1F00000000 window as Device memory.  GEM sits
 * at RP1 offset 0x100000 and the RP1 clock manager at 0x18000; ETH_RST_N is
 * GPIO32.  Inbound DMA uses the PCIe BAR2 window at PCIe 0x10_00000000,
 * which maps to host physical address 0.  This driver polls raw Ethernet
 * frames with 64-bit DMA descriptors and leaves interrupts disabled.
 *
 * Register programming, clock/MDIO/PHY quirks and the descriptor layout
 * follow YiYiYa's duck/modules/net/rp1_gem.c, adapted to OS-Anything's
 * cpu.v1 cache/counter helpers and rp1-gem component structure.
 */

#include "net_ops.h"
#if defined(OA_USER_MODE)
#include "mk.h"
#else
#include "cpu.h"
#endif

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

#if defined(OA_USER_MODE)
/* The app MMIO window maps RP1 0x1f00000000..0x1f00110000 at 0x48600000. */
#define RP1_CPU_BASE 0x48600000ULL
#else
#define RP1_CPU_BASE 0x1F00000000ULL
#endif
#define GEM_BASE (RP1_CPU_BASE + 0x100000ULL)
#define GEM_SIZE 0x4000U
#define CLK_BASE (RP1_CPU_BASE + 0x18000ULL)
/* GPIO32: RP1 bank 1 (starting at 28), pin 4, active-low PHY reset. */
#define PHY_RST_CTRL (RP1_CPU_BASE + 0xD0000ULL + 0x4000ULL + 4ULL * 8ULL + 4ULL)
#define PHY_RST_PAD (RP1_CPU_BASE + 0xF0000ULL + 0x4004ULL + 4ULL * 4ULL)
/* PCIe inbound BAR2: PCIe address 0x10_00000000 maps to host memory 0. */
#define GEM_DMA_ADD 0x1000000000ULL

#define CLK_ETH_CTRL 0x064U
#define CLK_ETH_DIV 0x068U
#define CLK_ETH_SEL 0x070U
#define CLK_ETH_TSU_CTRL 0x134U
#define CLK_ETH_TSU_DIV 0x138U
#define CLK_ETH_TSU_SEL 0x140U
#define CLK_CTRL_ENABLE (1U << 11)
#define CLK_CTRL_AUXSRC_SHIFT 5

#define GEM_NCR 0x0000U
#define GEM_NCFGR 0x0004U
#define GEM_NSR 0x0008U
#define GEM_USRIO 0x000cU
#define GEM_DMACFG 0x0010U
#define GEM_TSR 0x0014U
#define GEM_RBQP 0x0018U
#define GEM_TBQP 0x001cU
#define GEM_RSR 0x0020U
#define GEM_IDR 0x002cU
#define GEM_MAN 0x0034U
#define GEM_SA1B 0x0088U
#define GEM_SA1T 0x008cU
#define GEM_MID 0x00fcU
#define GEM_DCFG1 0x0280U
#define GEM_DCFG6 0x0294U
#define GEM_TBQPH 0x04c8U
#define GEM_RBQPH 0x04d4U

#define NCR_RE (1U << 2)
#define NCR_TE (1U << 3)
#define NCR_MPE (1U << 4)
#define NCR_TSTART (1U << 9)
#define NCR_MIIONRGMII (1U << 28)
#define USRIO_RGMII (1U << 0)
#define NSR_IDLE (1U << 2)
#define NCFGR_SPD (1U << 0)
#define NCFGR_FD (1U << 1)
#define NCFGR_CAF (1U << 4)
#define NCFGR_GBE (1U << 10)
#define NCFGR_CLK_SHIFT 18
#define NCFGR_CLK_DIV96 5U
#define NCFGR_DBW_SHIFT 21
#define DMACFG_FBLDO_16 16U
#define DMACFG_RXBMS_FULL (3U << 8)
#define DMACFG_TXPBMS (1U << 10)
#define DMACFG_RXBS_SHIFT 16
#define DMACFG_ADDR64 (1U << 30)
#define DCFG6_DAW64 (1U << 23)

#define RX_USED (1U << 0)
#define RX_WRAP (1U << 1)
#define RX_SOF (1U << 14)
#define RX_EOF (1U << 15)
#define TX_LAST (1U << 15)
#define TX_WRAP (1U << 30)
#define TX_USED (1U << 31)

#define MII_BMCR 0U
#define MII_BMSR 1U
#define MII_PHYSID1 2U
#define MII_PHYSID2 3U
#define MII_ADVERTISE 4U
#define MII_CTRL1000 9U
#define MII_STAT1000 10U
#define ADVERTISE_ALL 0x01e1U
#define ADVERTISE_1000FULL 0x0200U
#define ADVERTISE_1000HALF 0x0100U
#define BMCR_RESET (1U << 15)
#define BMCR_ANENABLE (1U << 12)
#define BMCR_ANRESTART (1U << 9)
#define BMSR_LSTATUS (1U << 2)
#define LPA_1000FULL (1U << 11)
#define LPA_1000HALF (1U << 10)

#define GEM_MTU 2048U
#define RX_NUM 8U
#define TX_NUM 4U

typedef struct {
    volatile u32 addr;
    volatile u32 ctrl;
    volatile u32 addrh;
    volatile u32 rsvd;
} gem_desc_t;

typedef struct {
    u8 mac[6];
    u32 phy;
    u32 have_phy;
    u32 phy_id;
    u32 link_up;
    u32 speed;
    u32 duplex;
    u32 ready;
    u32 dma64;
    u32 rx_next;
    u32 tx_next;
    u32 rx_frames;
    u32 rx_errors;
    u32 tx_frames;
    u32 tx_errors;
    u32 tx_busy;
    u32 mid;
    u32 dcfg1;
    u32 dcfg6;
    u32 clk_eth;
    u32 last_bmsr;
    u32 last_stat19;
} gem_state_t;

static gem_state_t g_gem;
/* Keep each DMA object inside one 4 KiB page: user-mode mk_phys() returns a
 * page-contiguous physical range for each descriptor array/buffer row. */
static gem_desc_t g_rx_desc[RX_NUM] __attribute__((aligned(4096)));
static gem_desc_t g_tx_desc[TX_NUM] __attribute__((aligned(4096)));
static u8 g_rx_buf[RX_NUM][GEM_MTU] __attribute__((aligned(4096)));
static u8 g_tx_buf[TX_NUM][GEM_MTU] __attribute__((aligned(4096)));

static void gem_memcpy(void *dst, const void *src, u32 len) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (u32 i = 0; i < len; i++) {
        d[i] = s[i];
    }
}

static void gem_memset(void *dst, u8 value, u32 len) {
    u8 *d = (u8 *)dst;
    for (u32 i = 0; i < len; i++) {
        d[i] = value;
    }
}

static inline void gem_barrier(void) {
#if defined(OA_USER_MODE)
    __asm__ volatile("dsb sy; isb" ::: "memory");
#else
    cpu_barrier();
#endif
}

static u64 gem_counter_freq(void) {
#if defined(OA_USER_MODE)
    u64 value;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
#else
    return cpu_counter_freq();
#endif
}

static u64 gem_counter_read(void) {
#if defined(OA_USER_MODE)
    u64 value;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
#else
    return cpu_counter_read();
#endif
}

static inline u32 gem_read(u32 off) {
    return *(volatile u32 *)(unsigned long)(GEM_BASE + off);
}

static inline void gem_write(u32 off, u32 val) {
    *(volatile u32 *)(unsigned long)(GEM_BASE + off) = val;
    gem_barrier();
}

static inline u32 clk_read(u32 off) {
    return *(volatile u32 *)(unsigned long)(CLK_BASE + off);
}

static inline void clk_write(u32 off, u32 val) {
    *(volatile u32 *)(unsigned long)(CLK_BASE + off) = val;
    gem_barrier();
}

static u32 gem_mmio_read(u64 addr) {
    return *(volatile u32 *)(unsigned long)addr;
}

static void gem_mmio_write(u64 addr, u32 val) {
    *(volatile u32 *)(unsigned long)addr = val;
    gem_barrier();
}

static void gem_udelay(u32 us) {
    u64 freq = gem_counter_freq();
    if (freq < 1000000ULL || freq > 1000000000ULL) {
        volatile u32 i;
        for (i = 0; i < us * 1000U; i++) {
        }
        return;
    }
    u64 ticks = (freq / 1000000ULL) * (u64)us;
    if (ticks == 0) {
        ticks = 1;
    }
    u64 start = gem_counter_read();
    while ((gem_counter_read() - start) < ticks) {
    }
}

static void gem_dcache_clean(void *ptr, u32 len) {
#if defined(OA_USER_MODE)
    (void)mk_cache_flush((unsigned long)ptr, (unsigned long)len);
#else
    cpu_cache_clean_range((unsigned long)ptr, (unsigned long)ptr + len);
#endif
}

static void gem_dcache_invalidate(void *ptr, u32 len) {
#if defined(OA_USER_MODE)
    (void)mk_cache_flush((unsigned long)ptr, (unsigned long)len);
#else
    cpu_cache_invalidate_range((unsigned long)ptr, (unsigned long)ptr + len);
#endif
}

static void gem_clock_on(u32 ctrl, u32 div, u32 sel) {
    u32 c = clk_read(ctrl);
    /* CLK_ETH has no standard parent clock.  aux0 is pll_sys_sec (125 MHz)
     * and RP1 requires tx_clk to stay at 125 MHz; 100M is divided in GEM.
     * Setting SEL bit0 selects aux while AUXSRC stays 0. */
    clk_write(div, 1);
    clk_write(sel, 1);
    c &= ~(0x1fU << CLK_CTRL_AUXSRC_SHIFT);
    c |= CLK_CTRL_ENABLE;
    clk_write(ctrl, c);
}

static int gem_mdio_wait(void) {
    for (int t = 0; t < 500; t++) {
        if (gem_read(GEM_NSR) & NSR_IDLE) {
            return 0;
        }
        gem_udelay(10);
    }
    return -1;
}

static u32 gem_mdio_pack(u32 phy, u32 reg, u32 op, u32 data) {
    return (1U << 30) | (op << 28) | ((phy & 0x1fU) << 23) |
           ((reg & 0x1fU) << 18) | (2U << 16) | (data & 0xffffU);
}

static int gem_mdio_read(u32 phy, u32 reg, u32 *val) {
    if (gem_mdio_wait() != 0) {
        return -1;
    }
    gem_write(GEM_MAN, gem_mdio_pack(phy, reg, 2, 0));
    if (gem_mdio_wait() != 0) {
        return -1;
    }
    *val = gem_read(GEM_MAN) & 0xffffU;
    return 0;
}

static int gem_mdio_write(u32 phy, u32 reg, u32 val) {
    if (gem_mdio_wait() != 0) {
        return -1;
    }
    gem_write(GEM_MAN, gem_mdio_pack(phy, reg, 1, val));
    return gem_mdio_wait();
}

static int gem_phy_find(void) {
    for (u32 i = 0; i < 32; i++) {
        u32 bmsr = 0;
        if (gem_mdio_read(i, MII_BMSR, &bmsr) != 0) {
            continue;
        }
        g_gem.last_bmsr = bmsr;
        if (bmsr == 0 || bmsr == 0xffffU || bmsr == 0xdeadU) {
            continue;
        }
        u32 id1 = 0;
        u32 id2 = 0;
        gem_mdio_read(i, MII_PHYSID1, &id1);
        gem_mdio_read(i, MII_PHYSID2, &id2);
        g_gem.phy = i;
        g_gem.have_phy = 1;
        g_gem.phy_id = (id1 << 16) | id2;
        return 0;
    }
    return -1;
}

static void gem_apply_link(void);

static void gem_phy_poll(void) {
    u32 bmsr = 0;
    u32 stat = 0;
    if (!g_gem.have_phy) {
        return;
    }
    u32 prev_link = g_gem.link_up;
    u32 prev_speed = g_gem.speed;
    u32 prev_duplex = g_gem.duplex;
    if (gem_mdio_read(g_gem.phy, MII_BMSR, &bmsr) != 0) {
        return;
    }
    /* Read twice to clear latched link status bits. */
    if (gem_mdio_read(g_gem.phy, MII_BMSR, &bmsr) == 0) {
        g_gem.last_bmsr = bmsr;
    }
    if (bmsr == 0xffffU || bmsr == 0xdeadU ||
        (bmsr & BMSR_LSTATUS) == 0) {
        g_gem.link_up = 0;
        g_gem.speed = 0;
        g_gem.duplex = 0;
    } else {
        /* BCM54213 negotiation result is in auxiliary status 0x19 bits
         * [10:8], not in BMCR; with autonegotiation BMCR speed bits stay 0. */
        if (gem_mdio_read(g_gem.phy, 0x19, &stat) == 0) {
            g_gem.last_stat19 = stat;
        }
        g_gem.link_up = 1;
        switch ((stat >> 8) & 7U) {
        case 7:
            g_gem.speed = 1000;
            g_gem.duplex = 1;
            break;
        case 6:
            g_gem.speed = 1000;
            g_gem.duplex = 0;
            break;
        case 5:
            g_gem.speed = 100;
            g_gem.duplex = 1;
            break;
        case 3:
            g_gem.speed = 100;
            g_gem.duplex = 0;
            break;
        case 2:
            g_gem.speed = 10;
            g_gem.duplex = 1;
            break;
        case 1:
            g_gem.speed = 10;
            g_gem.duplex = 0;
            break;
        default: {
            u32 gstat = 0;
            u32 bmcr = 0;
            gem_mdio_read(g_gem.phy, MII_STAT1000, &gstat);
            gem_mdio_read(g_gem.phy, 5, &bmcr);
            g_gem.duplex = 1;
            if (gstat & LPA_1000FULL) {
                g_gem.speed = 1000;
            } else if (gstat & LPA_1000HALF) {
                g_gem.speed = 1000;
                g_gem.duplex = 0;
            } else if (bmcr & 0x0100U) {
                g_gem.speed = 100;
            } else if (bmcr & 0x0080U) {
                g_gem.speed = 100;
                g_gem.duplex = 0;
            } else {
                g_gem.speed = 10;
                g_gem.duplex = (bmcr & 0x0040U) ? 1 : 0;
            }
            break;
        }
        }
    }
    if (g_gem.ready &&
        (g_gem.link_up != prev_link || g_gem.speed != prev_speed ||
         g_gem.duplex != prev_duplex)) {
        gem_apply_link();
    }
}

/* DCFG1 data bus width: 4 = 128-bit, 2 = 64-bit.  Configuring 32-bit leaves
 * only ownership bits in descriptor writebacks and the status word stays 0. */
static u32 gem_ncfgr_dbw(void) {
    u32 def = (gem_read(GEM_DCFG1) >> 25) & 7U;
    if (def == 4) {
        return 2U << NCFGR_DBW_SHIFT;
    }
    if (def == 2) {
        return 1U << NCFGR_DBW_SHIFT;
    }
    return 0;
}

static void gem_apply_link(void) {
    u32 ncr = gem_read(GEM_NCR);
    u32 cfg = (NCFGR_CLK_DIV96 << NCFGR_CLK_SHIFT) | NCFGR_CAF |
              gem_ncfgr_dbw();
    if (g_gem.duplex) {
        cfg |= NCFGR_FD;
    }
    if (g_gem.speed == 1000) {
        cfg |= NCFGR_GBE;
    } else if (g_gem.speed == 100) {
        cfg |= NCFGR_SPD;
    }
    if (ncr & (NCR_RE | NCR_TE)) {
        gem_write(GEM_NCR, ncr & ~(NCR_RE | NCR_TE));
    }
    gem_write(GEM_NCFGR, cfg);
    if (ncr & (NCR_RE | NCR_TE)) {
        gem_write(GEM_NCR, ncr);
    }
}

static u64 gem_dma_addr(const void *ptr) {
#if defined(OA_USER_MODE)
    long pa = mk_phys(ptr);
    if (pa <= 0) {
        return 0;
    }
    return (u64)(unsigned long)pa + GEM_DMA_ADD;
#else
    return (u64)(unsigned long)ptr + GEM_DMA_ADD;
#endif
}

static u32 gem_dma_lo(const void *ptr) {
    return (u32)gem_dma_addr(ptr);
}

static u32 gem_dma_hi(const void *ptr) {
    return (u32)(gem_dma_addr(ptr) >> 32);
}

/* PHY reset is GPIO32, active low.  Without toggling it MDIO reads all
 * 0xffff on Pi5. */
static void gem_phy_reset_gpio(void) {
    u32 pad = gem_mmio_read(PHY_RST_PAD);
    if (pad != 0xdeaddeadU && pad != 0xffffffffU) {
        pad &= ~0x80U;
        pad = (pad & ~0x30U) | 0x10U;
        gem_mmio_write(PHY_RST_PAD, pad);
    }
    gem_mmio_write(PHY_RST_CTRL, 5U | (2U << 12) | (3U << 14));
    gem_udelay(5000);
    gem_mmio_write(PHY_RST_CTRL, 5U | (3U << 12) | (3U << 14));
    gem_udelay(5000);
}

static void gem_rings_init(void) {
    gem_memset(g_rx_desc, 0, sizeof(g_rx_desc));
    gem_memset(g_tx_desc, 0, sizeof(g_tx_desc));
    for (u32 i = 0; i < RX_NUM; i++) {
        g_rx_desc[i].addr = gem_dma_lo(g_rx_buf[i]);
        g_rx_desc[i].addrh = gem_dma_hi(g_rx_buf[i]);
        g_rx_desc[i].ctrl = 0;
        if (i + 1 == RX_NUM) {
            g_rx_desc[i].addr |= RX_WRAP;
        }
    }
    for (u32 i = 0; i < TX_NUM; i++) {
        g_tx_desc[i].addr = gem_dma_lo(g_tx_buf[i]);
        g_tx_desc[i].addrh = gem_dma_hi(g_tx_buf[i]);
        g_tx_desc[i].ctrl = TX_USED;
        if (i + 1 == TX_NUM) {
            g_tx_desc[i].ctrl |= TX_WRAP;
        }
    }
    gem_dcache_clean(g_rx_desc, sizeof(g_rx_desc));
    gem_dcache_clean(g_tx_desc, sizeof(g_tx_desc));
    gem_write(GEM_RBQP, gem_dma_lo(g_rx_desc));
    gem_write(GEM_TBQP, gem_dma_lo(g_tx_desc));
    if (g_gem.dma64) {
        gem_write(GEM_RBQPH, gem_dma_hi(g_rx_desc));
        gem_write(GEM_TBQPH, gem_dma_hi(g_tx_desc));
    }
}

static int gem_hw_init(void) {
    u32 id = clk_read(CLK_ETH_CTRL);
    if (id == 0xdeaddeadU || id == 0xffffffffU) {
        return -1;
    }
    gem_clock_on(CLK_ETH_CTRL, CLK_ETH_DIV, CLK_ETH_SEL);
    gem_clock_on(CLK_ETH_TSU_CTRL, CLK_ETH_TSU_DIV, CLK_ETH_TSU_SEL);
    gem_udelay(1000);

    id = gem_read(GEM_MID);
    u32 dcfg6 = gem_read(GEM_DCFG6);
    g_gem.mid = id;
    g_gem.dcfg1 = gem_read(GEM_DCFG1);
    g_gem.dcfg6 = dcfg6;
    g_gem.clk_eth = clk_read(CLK_ETH_CTRL);
    if (id == 0 || id == 0xffffffffU || id == 0xdeaddeadU) {
        return -2;
    }
    if ((dcfg6 & DCFG6_DAW64) == 0) {
        return -3;
    }
    g_gem.dma64 = 1;

    g_gem.mac[0] = 0x02;
    g_gem.mac[1] = 0x00;
    g_gem.mac[2] = 0x00;
    g_gem.mac[3] = 0x00;
    g_gem.mac[4] = 0x00;
    g_gem.mac[5] = 0x01;

    gem_write(GEM_NCR, 0);
    gem_write(GEM_IDR, 0xffffffffU);
    gem_write(GEM_NCFGR,
              (NCFGR_CLK_DIV96 << NCFGR_CLK_SHIFT) | gem_ncfgr_dbw());
    gem_write(GEM_USRIO, USRIO_RGMII);
    u32 ncr = NCR_MPE | NCR_MIIONRGMII;
    gem_write(GEM_NCR, ncr);
    gem_phy_reset_gpio();

    if (gem_phy_find() == 0) {
        gem_mdio_write(g_gem.phy, MII_BMCR, BMCR_RESET);
        for (u32 i = 0; i < 100; i++) {
            u32 v = 0;
            if (gem_mdio_read(g_gem.phy, MII_BMCR, &v) != 0) {
                break;
            }
            if ((v & BMCR_RESET) == 0) {
                break;
            }
            gem_udelay(1000);
        }
        gem_mdio_write(g_gem.phy, MII_ADVERTISE, ADVERTISE_ALL);
        gem_mdio_write(g_gem.phy, MII_CTRL1000,
                       ADVERTISE_1000FULL | ADVERTISE_1000HALF);
        gem_mdio_write(g_gem.phy, MII_BMCR, BMCR_ANENABLE | BMCR_ANRESTART);
        for (u32 i = 0; i < 150; i++) {
            gem_phy_poll();
            if (g_gem.link_up) {
                break;
            }
            gem_udelay(20000);
        }
    }

    gem_write(GEM_SA1B,
              g_gem.mac[0] | ((u32)g_gem.mac[1] << 8) |
                  ((u32)g_gem.mac[2] << 16) | ((u32)g_gem.mac[3] << 24));
    gem_write(GEM_SA1T, g_gem.mac[4] | ((u32)g_gem.mac[5] << 8));
    gem_apply_link();

    u32 dma = DMACFG_FBLDO_16 | DMACFG_RXBMS_FULL | DMACFG_TXPBMS |
              ((GEM_MTU / 64U) << DMACFG_RXBS_SHIFT);
    if (g_gem.dma64) {
        dma |= DMACFG_ADDR64;
    }
    gem_write(GEM_DMACFG, dma);
    gem_rings_init();
    gem_write(GEM_RSR, 0xffffffffU);
    gem_write(GEM_TSR, 0xffffffffU);
    gem_write(GEM_NCR, ncr | NCR_RE | NCR_TE);
    if (g_gem.dma64) {
        gem_write(GEM_RBQPH, gem_dma_hi(g_rx_desc));
        gem_write(GEM_TBQPH, gem_dma_hi(g_tx_desc));
    }
    return 0;
}

static int gem_rx_find(gem_desc_t *d, u32 *flen) {
    u32 w[3];
    w[0] = d->ctrl;
    w[1] = d->addrh;
    w[2] = d->rsvd;
    for (u32 i = 0; i < 3; i++) {
        if ((w[i] & RX_SOF) != 0 && (w[i] & RX_EOF) != 0) {
            *flen = w[i] & 0x1fffU;
            if (*flen >= 14 && *flen <= GEM_MTU) {
                return 1;
            }
        }
    }
    return 0;
}

static int gem_read_instance(int instance, unsigned char *buf,
                             unsigned int len) {
    if (instance != 0 || !g_gem.ready || !buf || len == 0) {
        return -22;
    }
    gem_phy_poll();
    if (!g_gem.link_up) {
        return 0;
    }
    /* REC/BNA are write-1-to-clear; otherwise the ring stops when full. */
    gem_write(GEM_RSR, 0xffffffffU);
    for (u32 n = 0; n < RX_NUM; n++) {
        u32 idx = g_gem.rx_next;
        gem_desc_t *d = &g_rx_desc[idx];
        gem_dcache_invalidate(d, sizeof(*d));
        u32 addr = d->addr;
        if ((addr & RX_USED) == 0) {
            return 0;
        }
        u32 flen = 0;
        if (!gem_rx_find(d, &flen)) {
            gem_udelay(20);
            gem_dcache_invalidate(d, sizeof(*d));
            addr = d->addr;
        }
        g_gem.rx_next = (idx + 1) % RX_NUM;
        if (gem_rx_find(d, &flen)) {
            gem_dcache_invalidate(g_rx_buf[idx], flen);
            if (flen > len) {
                flen = len;
            }
            gem_memcpy(buf, g_rx_buf[idx], flen);
            g_gem.rx_frames++;
            d->addr = addr & ~RX_USED;
            gem_dcache_clean(d, sizeof(*d));
            return (int)flen;
        }
        g_gem.rx_errors++;
        d->addr = addr & ~RX_USED;
        gem_dcache_clean(d, sizeof(*d));
    }
    return 0;
}

static int gem_write_instance(int instance, const unsigned char *buf,
                              unsigned int len) {
    if (instance != 0 || !g_gem.ready || !buf || len == 0) {
        return -22;
    }
    gem_phy_poll();
    if (!g_gem.link_up) {
        return 0;
    }
    if (len > GEM_MTU) {
        len = GEM_MTU;
    }
    u32 n = g_gem.tx_next;
    gem_desc_t *d = &g_tx_desc[n];
    gem_dcache_invalidate(d, sizeof(*d));
    if ((d->ctrl & TX_USED) == 0) {
        for (u32 spin = 0; spin < 500 && (d->ctrl & TX_USED) == 0; spin++) {
            gem_udelay(20);
            gem_dcache_invalidate(d, sizeof(*d));
        }
    }
    if ((d->ctrl & TX_USED) == 0) {
        g_gem.tx_busy++;
        return 0;
    }
    u8 *dst = g_tx_buf[n];
    u32 tlen = len < 60U ? 60U : len;
    gem_memcpy(dst, buf, len);
    if (tlen > len) {
        gem_memset(dst + len, 0, tlen - len);
    }
    gem_dcache_clean(dst, tlen);
    u32 ctrl = (tlen & 0x3fffU) | TX_LAST;
    if (n + 1 == TX_NUM) {
        ctrl |= TX_WRAP;
    }
    d->ctrl = ctrl;
    gem_dcache_clean(d, sizeof(*d));
    g_gem.tx_next = (n + 1) % TX_NUM;
    gem_write(GEM_NCR, gem_read(GEM_NCR) | NCR_TSTART);
    g_gem.tx_frames++;
    return (int)len;
}

static int gem_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_gem.ready) {
        return 0;
    }
    gem_memset(&g_gem, 0, sizeof(g_gem));
    int rc = gem_hw_init();
    if (rc != 0) {
        g_gem.ready = 0;
        return rc;
    }
    g_gem.ready = 1;
    return 0;
}

static int gem_mac_instance(int instance, unsigned char *buf) {
    if (instance != 0 || !g_gem.ready || !buf) {
        return -22;
    }
    for (u32 i = 0; i < 6; i++) {
        buf[i] = g_gem.mac[i];
    }
    return 0;
}

static int gem_link_instance(int instance, unsigned int *speed_mbps,
                             unsigned int *duplex) {
    if (instance != 0 || !g_gem.ready) {
        return -22;
    }
    gem_phy_poll();
    if (speed_mbps) {
        *speed_mbps = g_gem.speed;
    }
    if (duplex) {
        *duplex = g_gem.duplex;
    }
    return g_gem.link_up ? 1 : 0;
}

static int gem_info_instance(int instance, unsigned int *info,
                             unsigned int count) {
    if (instance != 0 || !g_gem.ready || (!info && count != 0)) {
        return -22;
    }
    unsigned int values[12];
    values[0] = g_gem.mid;
    values[1] = g_gem.dcfg1;
    values[2] = g_gem.dcfg6;
    values[3] = g_gem.clk_eth;
    values[4] = g_gem.have_phy ? g_gem.phy : 0xffffffffU;
    values[5] = g_gem.phy_id;
    values[6] = g_gem.have_phy;
    values[7] = g_gem.last_bmsr;
    values[8] = g_gem.last_stat19;
    values[9] = g_gem.link_up;
    values[10] = g_gem.speed;
    values[11] = g_gem.duplex;
    u32 n = count < 12U ? count : 12U;
    for (u32 i = 0; i < n; i++) {
        info[i] = values[i];
    }
    return (int)n;
}

static int gem_stats_instance(int instance, unsigned int *stats,
                              unsigned int count) {
    if (instance != 0 || !g_gem.ready || (!stats && count != 0)) {
        return -22;
    }
    u32 values[5];
    values[0] = g_gem.rx_frames;
    values[1] = g_gem.rx_errors;
    values[2] = g_gem.tx_frames;
    values[3] = g_gem.tx_errors;
    values[4] = g_gem.tx_busy;
    u32 n = count < 5U ? count : 5U;
    for (u32 i = 0; i < n; i++) {
        stats[i] = values[i];
    }
    return (int)n;
}

const oa_net_ops_t rp1_gem_ops = {
    .init = gem_init_instance,
    .mac = gem_mac_instance,
    .link = gem_link_instance,
    .read = gem_read_instance,
    .write = gem_write_instance,
    .info = gem_info_instance,
    .stats = gem_stats_instance,
};

#if !defined(OA_USER_MODE)
#define NET_HANDLES 2

static int g_net_handle_used[NET_HANDLES];

static int net_handle_valid(int dev) {
    return dev >= 0 && dev < NET_HANDLES && g_net_handle_used[dev];
}

int net_open(const char *name) {
    (void)name;
    if (rp1_gem_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < NET_HANDLES; i++) {
        if (!g_net_handle_used[i]) {
            g_net_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int net_close(int dev) {
    if (!net_handle_valid(dev)) {
        return -22;
    }
    g_net_handle_used[dev] = 0;
    return 0;
}

int net_mac(int dev, unsigned char *buf) {
    return net_handle_valid(dev) ? rp1_gem_ops.mac(0, buf) : -22;
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    return net_handle_valid(dev)
               ? rp1_gem_ops.link(0, speed_mbps, duplex)
               : -22;
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    return net_handle_valid(dev) ? rp1_gem_ops.read(0, buf, len) : -22;
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    return net_handle_valid(dev) ? rp1_gem_ops.write(0, buf, len) : -22;
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    return net_handle_valid(dev) ? rp1_gem_ops.info(0, info, count) : -22;
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    return net_handle_valid(dev) ? rp1_gem_ops.stats(0, stats, count) : -22;
}
#endif /* !OA_USER_MODE */
