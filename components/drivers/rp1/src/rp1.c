/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Raspberry Pi 5 RP1 southbridge core driver.
 *
 * RP1 sits behind BCM2712 PCIe2.  Its three 32-bit BARs are:
 *   BAR0: MSI-X table/PBA (64 KiB) at PCIe 0x00800000
 *   BAR1: peripheral registers (4 MiB) at PCIe 0x00000000
 *   BAR2: shared SRAM (4 MiB) at PCIe 0x00400000
 * The PCIe2 outbound window maps CPU 0x1f00000000 to PCIe address 0, so the
 * peripherals are reachable at 0x1f00000000, SRAM at 0x1f00400000 and the
 * MSI-X table at 0x1f00800000.
 *
 * Interrupt delivery uses MIP0 at AXI 0x1000130000 translated to PCIe
 * address 0xFF_FFFF_F000 by inbound window 3.  MSI-X data N raises GIC
 * INTID 160 + N (MIP0 SPI 128 + GIC SPI base 32).  Inbound window 2 keeps
 * the 64 GiB DMA mapping at PCIe 0x10_00000000 -> RAM 0 used by rp1-gem.
 */

#include "rp1.h"
#include "pcie.h"
#include "cpu.h"

#define RP1_VENDOR_ID 0x1de4u
#define RP1_DEVICE_ID 0x0001u
#define RP1_PCIE_BUS 1u
#define RP1_PCIE_DEVFN 0u

#define RP1_OUTBOUND_CPU_BASE 0x1F00000000ULL
#define RP1_BAR0_PCI 0x00800000ULL
#define RP1_BAR1_PCI 0x00000000ULL
#define RP1_BAR2_PCI 0x00400000ULL
#define RP1_CPU_PERIPH (RP1_OUTBOUND_CPU_BASE + RP1_BAR1_PCI)
#define RP1_CPU_SRAM (RP1_OUTBOUND_CPU_BASE + RP1_BAR2_PCI)
#define RP1_CPU_MSIX (RP1_OUTBOUND_CPU_BASE + RP1_BAR0_PCI)

#define RP1_DMA_PCI 0x1000000000ULL
#define RP1_DMA_SIZE 0x1000000000ULL

#define MIP0_AXI_BASE 0x1000130000ULL
#define MIP0_PCIE_BASE 0xFFFFFFF000ULL /* 0xFF_FFFF_F000 */
#define MIP0_WIN_SIZE 0x1000ULL

#define MIP0_INT_CFGL_HOST 0x20u
#define MIP0_INT_CFGH_HOST 0x30u
#define MIP0_INT_MASKL_HOST 0x40u
#define MIP0_INT_MASKH_HOST 0x50u
#define MIP0_INT_MASKL_VPU 0x60u
#define MIP0_INT_MASKH_VPU 0x70u

/* RP1 PCIe endpoint controller (APBS) register block inside BAR1. */
#define RP1_PCIE_APBS_BASE 0x108000ULL
#define RP1_MSIX_CFG_OFFSET 0x8ULL
#define RP1_PCIE_REG_SET 0x800ULL
#define RP1_PCIE_REG_CLR 0xC00ULL

#define RP1_MSIX_CFG_ENABLE (1u << 0)
#define RP1_MSIX_CFG_TEST (1u << 1)
#define RP1_MSIX_CFG_IACK (1u << 2)
#define RP1_MSIX_CFG_IACK_EN (1u << 3)

#define PCI_CAP_ID_MSIX 0x11u
#define PCI_CFG_COMMAND 0x04u
#define PCI_COMMAND_MEMORY_BUS_MASTER 0x0006u
#define PCI_CFG_CACHE_LINE 0x0Cu
#define PCI_CFG_BAR0 0x10u
#define PCI_MSIX_TABLE_OFFSET_IN_CAP 4u

static unsigned long long g_periph;
static unsigned long long g_sram;
static unsigned long long g_msix_table;
static unsigned int g_msix_vectors;
static int g_ready;

static inline void rp1_wr32(unsigned long long addr, unsigned int value) {
    *(volatile unsigned int *)(unsigned long)addr = value;
}

static int mip0_init(void) {
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_MASKL_HOST, 0);
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_MASKH_HOST, 0);
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_MASKL_VPU, 0xffffffffu);
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_MASKH_VPU, 0xffffffffu);
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_CFGL_HOST, 0xffffffffu);
    rp1_wr32(MIP0_AXI_BASE + MIP0_INT_CFGH_HOST, 0xffffffffu);
    cpu_barrier();
    return 0;
}

static unsigned long long msix_cfg_addr(unsigned int vector,
                                        unsigned int alias) {
    return g_periph + RP1_PCIE_APBS_BASE + alias + RP1_MSIX_CFG_OFFSET +
           (unsigned long long)vector * 4ULL;
}

int rp1_init(void) {
    if (g_ready) {
        return 0;
    }
    if (pcie_enable_bus(RP1_PCIE_BUS) != 0) {
        return -1;
    }
    unsigned int id =
        pcie_config_read32(RP1_PCIE_BUS, RP1_PCIE_DEVFN, 0);
    if (id == 0 || id == 0xffffffffu || id == 0xdeaddeadu) {
        return -2;
    }
    if ((id & 0xffffu) != RP1_VENDOR_ID ||
        ((id >> 16) & 0xffffu) != RP1_DEVICE_ID) {
        return -3;
    }

    /* Quiesce memory decode before reprogramming BARs. */
    int rc = pcie_config_write16(RP1_PCIE_BUS, RP1_PCIE_DEVFN,
                                 PCI_CFG_COMMAND, 0);
    if (rc != 0) {
        return -4;
    }
    unsigned int cache =
        pcie_config_read32(RP1_PCIE_BUS, RP1_PCIE_DEVFN, PCI_CFG_CACHE_LINE);
    rc = pcie_config_write32(RP1_PCIE_BUS, RP1_PCIE_DEVFN,
                             PCI_CFG_CACHE_LINE,
                             (cache & ~0xffu) | 16u);
    if (rc != 0) {
        return -4;
    }
    rc = pcie_bar_assign(RP1_PCIE_BUS, RP1_PCIE_DEVFN, 0, RP1_BAR0_PCI);
    if (rc != 0) {
        return -5;
    }
    rc = pcie_bar_assign(RP1_PCIE_BUS, RP1_PCIE_DEVFN, 1, RP1_BAR1_PCI);
    if (rc != 0) {
        return -6;
    }
    rc = pcie_bar_assign(RP1_PCIE_BUS, RP1_PCIE_DEVFN, 2, RP1_BAR2_PCI);
    if (rc != 0) {
        return -7;
    }
    rc = pcie_config_write16(RP1_PCIE_BUS, RP1_PCIE_DEVFN, PCI_CFG_COMMAND,
                             PCI_COMMAND_MEMORY_BUS_MASTER);
    if (rc != 0) {
        return -8;
    }

    /* 64 GiB DMA window used by rp1-gem descriptors/buffers. */
    rc = pcie_set_inbound_window(2, RP1_DMA_PCI, 0, RP1_DMA_SIZE);
    if (rc != 0) {
        return -9;
    }
    /* Translate MSI-X message address 0xFF_FFFF_F000 to MIP0 MMIO. */
    rc = pcie_set_inbound_window(3, MIP0_PCIE_BASE, MIP0_AXI_BASE,
                                 MIP0_WIN_SIZE);
    if (rc != 0) {
        return -10;
    }
    mip0_init();

    int cap = pcie_find_capability(RP1_PCIE_BUS, RP1_PCIE_DEVFN,
                                   PCI_CAP_ID_MSIX);
    if (cap < 0x40) {
        return -11;
    }
    unsigned int cap_word =
        pcie_config_read32(RP1_PCIE_BUS, RP1_PCIE_DEVFN, (unsigned int)cap);
    if (cap_word == 0xffffffffu) {
        return -11;
    }
    unsigned int msgctl = (cap_word >> 16) & 0xffffu;
    g_msix_vectors = (msgctl & 0x07ffu) + 1u;
    if (g_msix_vectors == 0 || g_msix_vectors > 64u) {
        return -12;
    }
    unsigned int table = pcie_config_read32(
        RP1_PCIE_BUS, RP1_PCIE_DEVFN,
        (unsigned int)cap + PCI_MSIX_TABLE_OFFSET_IN_CAP);
    if ((table & 0x7u) != 0) {
        /* RP1 exposes the MSI-X table through BAR0. */
        return -13;
    }
    unsigned int table_offset = table & ~0x7u;
    g_msix_table = RP1_CPU_MSIX + table_offset;

    msgctl = (msgctl & ~(1u << 14)) | (1u << 15);
    rc = pcie_config_write16(RP1_PCIE_BUS, RP1_PCIE_DEVFN,
                             (unsigned int)cap + 2u,
                             (unsigned short)msgctl);
    if (rc != 0) {
        return -14;
    }

    g_periph = RP1_CPU_PERIPH;
    g_sram = RP1_CPU_SRAM;
    g_ready = 1;
    cpu_barrier();
    return 0;
}

unsigned long long rp1_periph_base(void) {
    return g_ready ? g_periph : 0;
}

unsigned long long rp1_sram_base(void) {
    return g_ready ? g_sram : 0;
}

unsigned int rp1_msix_vectors(void) {
    return g_ready ? g_msix_vectors : 0;
}

int rp1_msix_enable(unsigned int vector, unsigned long long msg_addr,
                    unsigned int data) {
    if (!g_ready || vector >= g_msix_vectors || !g_msix_table) {
        return -22;
    }
    if ((msg_addr & 0x7ULL) != 0) {
        return -22;
    }
    volatile unsigned int *entry =
        (volatile unsigned int *)(unsigned long)(g_msix_table +
                                                (unsigned long long)vector * 16ULL);
    entry[0] = (unsigned int)(msg_addr & 0xffffffffULL);
    entry[1] = (unsigned int)(msg_addr >> 32);
    entry[2] = data;
    cpu_barrier();
    entry[3] = 0; /* unmask vector */
    cpu_barrier();
    rp1_wr32(msix_cfg_addr(vector, RP1_PCIE_REG_SET),
             RP1_MSIX_CFG_ENABLE | RP1_MSIX_CFG_IACK_EN);
    cpu_barrier();
    return 0;
}

int rp1_msix_disable(unsigned int vector) {
    if (!g_ready || vector >= g_msix_vectors || !g_msix_table) {
        return -22;
    }
    volatile unsigned int *entry =
        (volatile unsigned int *)(unsigned long)(g_msix_table +
                                                (unsigned long long)vector * 16ULL);
    entry[3] = 1; /* mask vector */
    cpu_barrier();
    rp1_wr32(msix_cfg_addr(vector, RP1_PCIE_REG_CLR),
             RP1_MSIX_CFG_ENABLE | RP1_MSIX_CFG_TEST |
                 RP1_MSIX_CFG_IACK_EN | RP1_MSIX_CFG_IACK);
    cpu_barrier();
    return 0;
}

int rp1_msix_ack(unsigned int vector) {
    if (!g_ready || vector >= g_msix_vectors) {
        return -22;
    }
    rp1_wr32(msix_cfg_addr(vector, RP1_PCIE_REG_SET), RP1_MSIX_CFG_IACK);
    cpu_barrier();
    return 0;
}

unsigned int rp1_irq_number(unsigned int vector) {
    if (!g_ready || vector >= g_msix_vectors || vector >= 64u) {
        return 0;
    }
    /* MIP0 maps MSI-X data N to GIC SPI 128+N, INTID = 32+SPI. */
    return 160u + vector;
}
