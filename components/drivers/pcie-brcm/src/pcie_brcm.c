/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Broadcom BCM2712 PCIe2 root complex driver.
 *
 * The Pi5 firmware normally leaves the PCIe2 link to RP1 trained, but it does
 * not configure the root-port bridge window or the RP1 BARs for the kernel.
 * Register offsets and the training/window sequence follow the Raspberry Pi
 * Linux pcie-brcmstb driver and EwokOS/YiYiYa's rp1.c.
 */

#include "pcie.h"

#define BCM2712_PCIE2_BASE 0x1000120000UL
#define BCM2712_PCIE2_RESCAL_PAGE 0x1000119000UL
#define BCM2712_PCIE2_RESET_PAGE 0x1001504000UL

/* Root-port config header (RC config space is at the start of the block). */
#define PCI_CFG_COMMAND 0x04
#define PCI_CFG_CACHE_LINE 0x0c
#define PCI_CFG_SECONDARY_BUS 0x19
#define PCI_CFG_SUBORDINATE_BUS 0x1a
#define PCI_CFG_MEMORY_BASE 0x20
#define PCI_CFG_MEMORY_LIMIT 0x22

#define PCI_COMMAND_MEM_MASTER 0x0006u

/* Broadcom STB PCIe registers. */
#define RC_CFG_VENDOR_SPECIFIC1 0x0188
#define RC_CFG_PRIV1_ID_VAL3 0x043c
#define RC_CFG_LINK_CAPABILITY 0x04dc
#define RC_DL_MDIO_ADDR 0x1100
#define RC_DL_MDIO_WR_DATA 0x1104
#define RC_PHY_CTL_15 0x184c
#define RC_MISC_MISC_CTRL 0x4008
#define RC_MISC_CPU_2_PCIE_MEM_WIN0_LO 0x400c
#define RC_MISC_CPU_2_PCIE_MEM_WIN0_HI 0x4010
#define RC_MISC_RC_BAR1_CONFIG_LO 0x402c
#define RC_MISC_RC_BAR1_CONFIG_HI 0x4030
#define RC_MISC_RC_BAR2_CONFIG_LO 0x4034
#define RC_MISC_RC_BAR2_CONFIG_HI 0x4038
#define RC_MISC_RC_BAR3_CONFIG_LO 0x403c
#define RC_MISC_RC_BAR4_CONFIG_LO 0x40d4
#define RC_MISC_RC_CONFIG_RETRY_TIMEOUT 0x405c
#define RC_MISC_PCIE_CTRL 0x4064
#define RC_MISC_PCIE_STATUS 0x4068
#define RC_MISC_CPU_2_PCIE_MEM_WIN0_BASE_LIMIT 0x4070
#define RC_MISC_CPU_2_PCIE_MEM_WIN0_BASE_HI 0x4080
#define RC_MISC_CPU_2_PCIE_MEM_WIN0_LIMIT_HI 0x4084
#define RC_MISC_UBUS_CTRL 0x40a4
#define RC_MISC_UBUS_TIMEOUT 0x40a8
#define RC_MISC_UBUS_BAR1_REMAP 0x40ac
#define RC_MISC_UBUS_BAR1_REMAP_HI 0x40b0
#define RC_MISC_UBUS_BAR2_REMAP 0x40b4
#define RC_MISC_UBUS_BAR3_REMAP 0x40bc
#define RC_MISC_UBUS_BAR4_REMAP 0x410c
#define RC_MISC_AXI_READ_ERROR_DATA 0x4170
#define RC_MISC_HARD_DEBUG 0x4304
#define RC_EXT_CFG_DATA 0x8000
#define RC_EXT_CFG_INDEX 0x9000
#define RC_BRCM_CAP_REGS 0x00ac

#define PCIE_STATUS_LINK_UP 0x30u /* PHYLINKUP | DL_ACTIVE */
#define MDIO_DONE 0x80000000u

static unsigned long g_base = BCM2712_PCIE2_BASE;
static int g_initialized;

static inline unsigned int rd32(unsigned long addr) {
    return *(volatile unsigned int *)addr;
}

static inline void wr32(unsigned long addr, unsigned int value) {
    *(volatile unsigned int *)addr = value;
}

static inline unsigned short rd16(unsigned long addr) {
    return *(volatile unsigned short *)addr;
}

static inline void wr16(unsigned long addr, unsigned short value) {
    *(volatile unsigned short *)addr = value;
}

static inline void wr8(unsigned long addr, unsigned char value) {
    *(volatile unsigned char *)addr = value;
}

static inline void dsb(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void delay_us(unsigned int us) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq < 1000000ULL || freq > 1000000000ULL) {
        for (volatile unsigned int i = 0; i < us * 1000u; i++) {
        }
        return;
    }
    unsigned long long start;
    unsigned long long now;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(start));
    unsigned long long delta = (freq / 1000000ULL) * us;
    if (delta == 0) {
        delta = 1;
    }
    do {
        __asm__ volatile("mrs %0, cntvct_el0" : "=r"(now));
    } while (now - start < delta);
}

static void rc_update(unsigned int off, unsigned int clear,
                      unsigned int set) {
    wr32(g_base + off, (rd32(g_base + off) & ~clear) | set);
    dsb();
}

static unsigned int encode_ibar_size(unsigned long long size) {
    int log2 = 0;
    while (log2 < 63 && (1ULL << log2) < size) {
        log2++;
    }
    if (log2 >= 12 && log2 <= 15) {
        return (unsigned int)(log2 - 12 + 0x1c);
    }
    if (log2 >= 16 && log2 <= 36) {
        return (unsigned int)(log2 - 15);
    }
    return 0;
}

int pcie_link_up(void) {
    unsigned int status = rd32(g_base + RC_MISC_PCIE_STATUS);
    return (status & PCIE_STATUS_LINK_UP) == PCIE_STATUS_LINK_UP;
}

unsigned int pcie_status(void) {
    return rd32(g_base + RC_MISC_PCIE_STATUS);
}

static void mdio_write(unsigned int reg, unsigned short data) {
    wr32(g_base + RC_DL_MDIO_ADDR, reg);
    (void)rd32(g_base + RC_DL_MDIO_ADDR);
    wr32(g_base + RC_DL_MDIO_WR_DATA, MDIO_DONE | data);
    for (int i = 0; i < 10; i++) {
        if ((rd32(g_base + RC_DL_MDIO_WR_DATA) & MDIO_DONE) == 0) {
            return;
        }
        delay_us(10);
    }
}

static void pcie_pll_setup(void) {
    static const unsigned char regs[] = {0x16, 0x17, 0x18, 0x19,
                                         0x1b, 0x1c, 0x1e};
    static const unsigned short data[] = {0x50b9, 0xbda1, 0x0094, 0x97b4,
                                          0x5030, 0x5030, 0x0007};
    mdio_write(0x1f, 0x1600);
    for (unsigned int i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        mdio_write(regs[i], data[i]);
    }
    delay_us(100);
}

static void pcie_dma_window(void) {
    rc_update(RC_MISC_MISC_CTRL, 0x00303400u,
              (1u << 12) | (1u << 13) | (1u << 20) | (1u << 10));
    rc_update(RC_MISC_UBUS_CTRL, 0, (1u << 13) | (1u << 19));
    wr32(g_base + RC_MISC_AXI_READ_ERROR_DATA, 0xffffffffu);
    wr32(g_base + RC_MISC_UBUS_TIMEOUT, 0x0b2d0000u);
    wr32(g_base + RC_MISC_RC_CONFIG_RETRY_TIMEOUT, 0x0aba0000u);

    /* 64 GiB inbound DMA window at PCIe address 0x10_00000000 -> RAM 0. */
    (void)pcie_set_inbound_window(2, 0x1000000000ULL, 0,
                                  0x1000000000ULL);
    /* Window 3 is left for the board/MSI controller (MIP0). */
    (void)pcie_set_inbound_window(3, 0, 0, 0);
    rc_update(RC_MISC_MISC_CTRL, 0xf8000000u, 21u << 27);
    dsb();
}

static int pcie_train(void) {
    unsigned int v;

    /* Pulse RESCAL for PCIe controller 2. */
    v = rd32(BCM2712_PCIE2_RESCAL_PAGE + 0x500);
    wr32(BCM2712_PCIE2_RESCAL_PAGE + 0x500, v | 1u);
    if ((rd32(BCM2712_PCIE2_RESCAL_PAGE + 0x500) & 1u) == 0) {
        return -1;
    }
    for (int i = 0; i < 40; i++) {
        if (rd32(BCM2712_PCIE2_RESCAL_PAGE + 0x508) & 1u) {
            break;
        }
        delay_us(25);
    }
    if ((rd32(BCM2712_PCIE2_RESCAL_PAGE + 0x508) & 1u) == 0) {
        return -2;
    }
    wr32(BCM2712_PCIE2_RESCAL_PAGE + 0x500,
         rd32(BCM2712_PCIE2_RESCAL_PAGE + 0x500) & ~1u);

    /* Pulse bridge reset 44 (bank 1 bit 12). */
    wr32(BCM2712_PCIE2_RESET_PAGE + 0x330, 1u << 12);
    delay_us(100);
    wr32(BCM2712_PCIE2_RESET_PAGE + 0x334, 1u << 12);
    delay_us(100);

    rc_update(RC_MISC_HARD_DEBUG, 1u << 27, 0);
    delay_us(100);

    pcie_pll_setup();
    rc_update(RC_PHY_CTL_15, 0xff, 0x12);

    /* Limit the link to Gen2 and advertise the bridge class. */
    unsigned int lnkcap = rd32(g_base + RC_BRCM_CAP_REGS + 0x0c);
    wr32(g_base + RC_BRCM_CAP_REGS + 0x0c, (lnkcap & ~0xfu) | 2u);
    unsigned short lnkctl2 = rd16(g_base + RC_BRCM_CAP_REGS + 0x30);
    wr16(g_base + RC_BRCM_CAP_REGS + 0x30, (lnkctl2 & ~0xfu) | 2u);
    rc_update(RC_CFG_PRIV1_ID_VAL3, 0x00ffffffu, 0x00060400u);
    rc_update(RC_CFG_VENDOR_SPECIFIC1, 0x0cu, 0);

    pcie_dma_window();
    pcie_set_outbound_window(0, 0x1F00000000UL, 0, 0xFFFFFFFCUL);

    /* Deassert RP1 PERST# and wait for the link to come up. */
    rc_update(RC_MISC_PCIE_CTRL, 1u << 2, 1u << 2);
    delay_us(100000);
    for (int i = 0; i < 900; i++) {
        if (pcie_link_up()) {
            return 0;
        }
        delay_us(1000);
    }
    return -3;
}

int pcie_init_with_base(unsigned long base) {
    if (base) {
        g_base = base;
    }
    if (!g_base) {
        return -22;
    }
    g_initialized = 0;
    dsb();

    if (!pcie_link_up()) {
        int ret = pcie_train();
        if (ret != 0) {
            return ret;
        }
    }

    pcie_dma_window();
    pcie_set_outbound_window(0, 0x1F00000000UL, 0, 0xFFFFFFFCUL);
    g_initialized = 1;
    dsb();
    return 0;
}

int pcie_init(void) {
    return pcie_init_with_base(0);
}

int pcie_set_outbound_window(unsigned int win, unsigned long cpu_base,
                             unsigned long pci_base, unsigned long size) {
    if (!g_base || win >= 4 || size == 0) {
        return -22;
    }
    if (cpu_base & 0xFFFFFUL) {
        return -22;
    }
    if (size - 1 > ~0UL - cpu_base) {
        return -22;
    }

    unsigned long long cpu_mb = (unsigned long long)cpu_base >> 20;
    unsigned long long limit_mb =
        ((unsigned long long)cpu_base + (unsigned long long)size - 1ULL) >> 20;
    unsigned long long cpu_mb_high = cpu_mb >> 12;
    unsigned long long limit_mb_high = limit_mb >> 12;
    if (cpu_mb_high > 0xffULL || limit_mb_high > 0xffULL) {
        return -22;
    }
    unsigned long long pci_base_u64 = (unsigned long long)pci_base;

    wr32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_LO + win * 8,
         (unsigned int)(pci_base_u64 & 0xffffffffULL));
    wr32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_HI + win * 8,
         (unsigned int)(pci_base_u64 >> 32));

    unsigned int base_limit =
        rd32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_BASE_LIMIT + win * 4);
    base_limit &= ~0xFFF00000u;
    base_limit &= ~0x0000FFF0u;
    base_limit |= (unsigned int)((limit_mb & 0xFFFULL) << 20);
    base_limit |= (unsigned int)((cpu_mb & 0xFFFULL) << 4);
    wr32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_BASE_LIMIT + win * 4,
         base_limit);

    wr32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_BASE_HI + win * 8,
         (unsigned int)cpu_mb_high);
    wr32(g_base + RC_MISC_CPU_2_PCIE_MEM_WIN0_LIMIT_HI + win * 8,
         (unsigned int)limit_mb_high);
    dsb();
    return 0;
}

int pcie_enable_bus(unsigned int secondary_bus) {
    if (!g_base || secondary_bus == 0 || secondary_bus > 255) {
        return -22;
    }
    wr8(g_base + PCI_CFG_CACHE_LINE, 16);
    wr8(g_base + PCI_CFG_SECONDARY_BUS, (unsigned char)secondary_bus);
    wr8(g_base + PCI_CFG_SUBORDINATE_BUS, (unsigned char)secondary_bus);
    wr16(g_base + PCI_CFG_MEMORY_BASE, 0);
    wr16(g_base + PCI_CFG_MEMORY_LIMIT, 0xfff0);
    wr16(g_base + PCI_CFG_COMMAND, PCI_COMMAND_MEM_MASTER);
    dsb();
    return 0;
}

static void cfg_select(unsigned int bus, unsigned int devfn) {
    wr32(g_base + RC_EXT_CFG_INDEX,
         ((bus & 0xffu) << 20) | ((devfn & 0xffu) << 12));
    dsb();
}

unsigned int pcie_config_read32(unsigned int bus, unsigned int devfn,
                                unsigned int where) {
    if (!g_base || where >= 0x1000u || (where & 3u)) {
        return 0xffffffffu;
    }
    if (bus == 0) {
        if (devfn != 0) {
            return 0xffffffffu;
        }
        return rd32(g_base + where);
    }
    if (!g_initialized || !pcie_link_up()) {
        return 0xffffffffu;
    }
    cfg_select(bus, devfn);
    return rd32(g_base + RC_EXT_CFG_DATA + where);
}

int pcie_config_write32(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned int value) {
    if (!g_base || where >= 0x1000u || (where & 3u)) {
        return -22;
    }
    if (bus == 0) {
        if (devfn != 0) {
            return -22;
        }
        wr32(g_base + where, value);
        dsb();
        return 0;
    }
    if (!g_initialized || !pcie_link_up()) {
        return -1;
    }
    cfg_select(bus, devfn);
    wr32(g_base + RC_EXT_CFG_DATA + where, value);
    dsb();
    return 0;
}

unsigned int pcie_config_read16(unsigned int bus, unsigned int devfn,
                                unsigned int where) {
    if (!g_base || where >= 0x1000u || (where & 1u)) {
        return 0xffffu;
    }
    if (bus == 0) {
        if (devfn != 0) {
            return 0xffffu;
        }
        return rd16(g_base + where);
    }
    if (!g_initialized || !pcie_link_up()) {
        return 0xffffu;
    }
    cfg_select(bus, devfn);
    return rd16(g_base + RC_EXT_CFG_DATA + where);
}

int pcie_config_write16(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned short value) {
    if (!g_base || where >= 0x1000u || (where & 1u)) {
        return -22;
    }
    if (bus == 0) {
        if (devfn != 0) {
            return -22;
        }
        wr16(g_base + where, value);
        dsb();
        return 0;
    }
    if (!g_initialized || !pcie_link_up()) {
        return -1;
    }
    cfg_select(bus, devfn);
    wr16(g_base + RC_EXT_CFG_DATA + where, value);
    dsb();
    return 0;
}

unsigned int pcie_config_read8(unsigned int bus, unsigned int devfn,
                               unsigned int where) {
    if (!g_base || where >= 0x1000u) {
        return 0xffu;
    }
    unsigned int word = pcie_config_read32(bus, devfn, where & ~3u);
    return (word >> ((where & 3u) * 8u)) & 0xffu;
}

int pcie_config_write8(unsigned int bus, unsigned int devfn,
                       unsigned int where, unsigned char value) {
    if (!g_base || where >= 0x1000u) {
        return -22;
    }
    if (bus == 0) {
        if (devfn != 0) {
            return -22;
        }
        wr8(g_base + where, value);
        dsb();
        return 0;
    }
    if (!g_initialized || !pcie_link_up()) {
        return -1;
    }
    cfg_select(bus, devfn);
    wr8(g_base + RC_EXT_CFG_DATA + where, value);
    dsb();
    return 0;
}

int pcie_find_capability(unsigned int bus, unsigned int devfn,
                         unsigned int cap_id) {
    if (!g_base || cap_id == 0 || cap_id > 0xffu) {
        return -22;
    }
    if ((pcie_config_read16(bus, devfn, 0x06) & 0x0010u) == 0) {
        return -1;
    }
    unsigned int ptr = pcie_config_read8(bus, devfn, 0x34) & 0xfcu;
    if (ptr < 0x40u) {
        return -1;
    }
    for (int i = 0; i < 64; i++) {
        if (ptr < 0x40u || ptr > 0xfcu || (ptr & 3u) != 0) {
            return -1;
        }
        unsigned int header = pcie_config_read32(bus, devfn, ptr);
        if (header == 0xffffffffu) {
            return -1;
        }
        if ((header & 0xffu) == cap_id) {
            return (int)ptr;
        }
        unsigned int next = (header >> 8) & 0xfcu;
        if (next == 0) {
            break;
        }
        ptr = next;
    }
    return -1;
}

int pcie_bar_assign(unsigned int bus, unsigned int devfn,
                    unsigned int bar, unsigned long long addr) {
    if (!g_base || bar > 5u || (addr & 0xfull) != 0) {
        return -22;
    }
    unsigned int where = 0x10u + bar * 4u;
    unsigned int low = pcie_config_read32(bus, devfn, where);
    if (low == 0xffffffffu) {
        return -1;
    }
    if ((low & 1u) != 0) {
        return -22;
    }
    unsigned int type = low & 0x6u;
    unsigned int flags = low & 0xfu;
    if (type == 0) {
        if (addr > 0xfffffff0ULL) {
            return -22;
        }
        return pcie_config_write32(
            bus, devfn, where,
            ((unsigned int)addr & 0xfffffff0u) | flags);
    }
    if (type == 0x4u) {
        if (bar >= 5u) {
            return -22;
        }
        int rc = pcie_config_write32(
            bus, devfn, where,
            (unsigned int)(addr & 0xfffffff0ULL) | flags);
        if (rc != 0) {
            return rc;
        }
        return pcie_config_write32(
            bus, devfn, where + 4u, (unsigned int)(addr >> 32));
    }
    return -22;
}

int pcie_set_inbound_window(unsigned int win, unsigned long long pci_base,
                            unsigned long long cpu_base,
                            unsigned long long size) {
    if (!g_base || win < 1u || win > 4u) {
        return -22;
    }
    unsigned int cfg_off = win <= 3u
                               ? RC_MISC_RC_BAR1_CONFIG_LO + (win - 1u) * 8u
                               : RC_MISC_RC_BAR4_CONFIG_LO;
    unsigned int remap_off = win <= 3u
                                 ? RC_MISC_UBUS_BAR1_REMAP + (win - 1u) * 8u
                                 : RC_MISC_UBUS_BAR4_REMAP;
    if (size == 0) {
        wr32(g_base + cfg_off, 0);
        wr32(g_base + cfg_off + 4u, 0);
        wr32(g_base + remap_off, 0);
        wr32(g_base + remap_off + 4u, 0);
        dsb();
        return 0;
    }
    if (size < 0x1000ULL || size > 0x1000000000ULL ||
        (size & (size - 1ULL)) != 0) {
        return -22;
    }
    if ((pci_base & (size - 1ULL)) != 0 || (cpu_base & 0xfffULL) != 0) {
        return -22;
    }
    if (pci_base > ~0ULL - size || cpu_base > ~0ULL - size) {
        return -22;
    }
    unsigned int encoded = encode_ibar_size(size);
    if (encoded == 0) {
        return -22;
    }
    unsigned int low = (unsigned int)pci_base;
    low = (low & ~0x1fu) | encoded;
    wr32(g_base + cfg_off, low);
    wr32(g_base + cfg_off + 4u, (unsigned int)(pci_base >> 32));
    wr32(g_base + remap_off,
         ((unsigned int)cpu_base & ~0xfffu) | 1u);
    wr32(g_base + remap_off + 4u, (unsigned int)(cpu_base >> 32));
    dsb();
    return 0;
}
