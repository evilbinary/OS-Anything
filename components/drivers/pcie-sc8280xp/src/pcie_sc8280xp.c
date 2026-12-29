/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / gaokun3 PCIe4 host bring-up for WCN6855.
 *
 * Adapted from the Q8B q8b-pcie user-space host driver (pcie.c,
 * pcie-qmp-v5.h), which follows the mainline Qualcomm DWC controller and
 * qcom-qmp-pcie QMP v5 tables.  The Linux/Gaokun3 DTS confirms the same
 * PCIe4 controller, QMP PHY, PERST/WAKE/CLKREQ pins, PMR735a 3.9V rail and
 * RPMh PMIC rails used by the Q8B board.  All MMIO is mapped with
 * mk_map_device()/mk_map_noncache(); interrupt handling is polled.
 */

#include "pcie.h"
#include "pcie_sc8280xp.h"

#include "pcie-qmp-v5.h"
#include "mk.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIT(n) (1u << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/* SC8280XP PCIe4 register blocks (sc8280xp.dtsi). */
#define PCIE4_PARF_PHYS        0x01c00000ULL
#define PCIE4_PHY_PHYS         0x01c06000ULL
#define PCIE4_DBI_PHYS         0x30000000ULL
#define PCIE4_ECAM_PHYS        0x400000000ULL /* controller AXI/ATU window */
#define PCIE4_GPIO_PHYS        0x0f180000ULL  /* TLMM GPIO128.. */
#define GCC_PHYS               0x00100000ULL
#define PCIE4_CMD_DB_PHYS      0x80860000ULL
#define PCIE4_RSC_PHYS         0x18220000ULL
#define PCIE4_SPMI_CORE_PHYS   0x0c440000ULL
#define PCIE4_SPMI_CFG_PHYS    0x0c408000ULL
#define PCIE4_SPMI_OBS_PHYS    0x0e600000ULL
#define PCIE4_SPMI_RW_BASE     0x0c600000ULL

/* SC8280XP PCIe2A register blocks (M.2 NVMe slot). */
#define PCIE2A_PARF_PHYS       0x01c20000ULL
#define PCIE2A_PHY_PHYS        0x01c24000ULL
#define PCIE2A_DBI_PHYS        0x3c000000ULL
#define PCIE2A_ECAM_PHYS       0x3c100000ULL
#define PCIE2A_ECAM_SIZE       0x00100000u
#define PCIE2A_CFG_TARGET      0x00100000ULL /* CFG0 -> downstream bus 1 */
#define PCIE2A_MEM32_BUS       0x3c300000ULL
#define PCIE2A_MEM32_PHYS      0x3c300000ULL
#define PCIE2A_MEM32_SIZE      0x01d00000ULL
#define PCIE2A_TCSR_PHYS       0x01fc8000ULL
#define PCIE2A_TCSR_SIZE       0x4000u
#define PCIE2A_TCSR_CONFIG_SEL 0x2044u
#define PCIE2A_PHY_SIZE        0x4000u
#define PCIE2A_PORT_B_OFFSET   0x2000u

#define PCIE4_PARF_SIZE        0x4000u
#define PCIE4_PHY_SIZE         0x2000u
#define PCIE4_DBI_SIZE         0x4000u
#define PCIE4_ECAM_SIZE        0x00800000u /* buses 0..7 */
#define PCIE4_GPIO_SIZE        0x20000u    /* GPIO128..159 */
#define GCC_SIZE               0x100000u
#define CMD_DB_SIZE            0x00020000u
#define RSC_SIZE               0x00010000u
#define SPMI_OBS_SIZE          0x00010000u
#define SPMI_RW_SIZE           0x00004000u

#define RSC_TCS_OFFSET         0x0d00u
#define RSC_IRQ_ENABLE         0x00u
#define RSC_IRQ_STATUS         0x04u
#define RSC_IRQ_CLEAR          0x08u

#define CMD_DB_MAGIC           0x0c0330dbu
#define CMD_DB_DATA_OFFSET     144u
#define CMD_DB_RSC_OFFSET      8u
#define CMD_DB_RSC_SIZE        16u
#define CMD_DB_ENTRY_SIZE      24u
#define CMD_DB_MAX_SLAVES      8u

#define PARF_LTSSM             0x1b0u
#define PARF_SYS_CTRL          0x000u
#define PARF_PM_CTRL           0x020u
/* RC PARF layout (local linux-6.5.10 pcie-qcom.c and Q8B reference). */
#define PARF_SLV_ADDR_SIZE     0x358u
#define PARF_SLV_ADDR_SIZE_HI  0x35cu
#define PARF_SID_OFFSET        0x234u
#define PARF_BDF_TRANSLATE_CFG 0x24cu
#define PARF_BDF_TO_SID_TABLE  0x2000u
#define PARF_BDF_TO_SID_CFG    0x2c00u
#define PARF_BDF_TO_SID_BYPASS BIT(0)
#define PARF_DEVICE_TYPE       0x1000u
#define PARF_PHY_CTRL          0x40u
#define PARF_MHI_RESET_CTRL    0x174u
#define PARF_AXI_MSTR_WR_ADDR_HALT_V2 0x1a8u
#define PARF_Q2A_FLUSH         0x1acu
#define PARF_NO_SNOOP_OVERRIDE 0x3d4u

#define GEN3_RELATED_OFF                   0x890u
#define GEN3_RELATED_OFF_ZRXDC_NONCOMPL    BIT(0)
#define GEN3_RELATED_OFF_RATE_SHADOW_MASK  (3u << 24)
#define GEN3_EQ_CONTROL_OFF                0x8a8u
#define GEN3_EQ_CONTROL_FB_MODE            0x0fu
#define GEN3_EQ_CONTROL_PHASE23_EXIT       BIT(4)
#define GEN3_EQ_CONTROL_PSET_REQ_VEC       (0xffffu << 8)
#define GEN3_EQ_CONTROL_FOM_INC_INITIAL    BIT(24)
#define GEN3_EQ_FB_MODE_DIR_CHANGE_OFF     0x8acu
#define GEN3_EQ_FB_T_MIN_PHASE23           (3u << 0)
#define GEN3_EQ_FB_N_EVALS                 (0xffu << 8)
#define GEN3_EQ_FB_MAX_PRE_CURSOR_DELTA    (0x1fu << 16)
#define GEN3_EQ_FB_MAX_POST_CURSOR_DELTA   (0x1fu << 24)

#define LTSSM_ENABLE           BIT(8)
#define LINK_DLL_ACTIVE        BIT(13)
#define PARF_STATUS            0x230u
#define FLUSH_COMPLETED        BIT(8)
#define SW_CLEAR_FLUSH_MODE    BIT(10)
#define FLUSH_MODE             BIT(11)
#define PCIE_LINK_TIMEOUT_MS   2000u
#define PCIE4_TRAIN_ATTEMPTS   3u

#define DBI_RO_WR_EN           0x8bcu
#define DBI_ATU_BASE           0x1000u

#define PCI_VENDOR_ID          0x00u
#define PCI_COMMAND            0x04u
#define PCI_CLASS_REVISION     0x08u
#define PCI_HEADER_TYPE        0x0cu
#define PCI_PRIMARY_BUS        0x18u
#define PCI_CAP_PTR            0x34u
#define PCI_BAR0               0x10u
#define PCI_CAP_ID_PM          0x01u
#define PCI_CAP_ID_VPD         0x03u
#define PCI_CAP_ID_MSI         0x05u
#define PCI_CAP_ID_EXP         0x10u
#define PCI_EXT_CAP_ID_SERIAL  0x0003u
#define PCI_COMMAND_MEMORY     0x0002u
#define PCI_COMMAND_MASTER     0x0004u

#define PCIE4_MEM32_BUS        0x40000000ULL
#define PCIE4_MEM32_PHY        0x410000000ULL
#define PCIE4_MEM32_SIZE       0x10000000ULL
#define PCIE4_MEM64_PHY        0x420000000ULL
#define PCIE4_MEM64_SIZE       0x20000000ULL

#define PCIE_EXT_CAP_ID_AER    0x0001u
#define PCIE_EXT_CAP_ID_L1SS   0x001eu
#define PCIE_DEVCTL_MPS_128_MRRS_512 0x200fu
#define PCIE_DEVCTL_128_512_MASK     0x78ffu
#define WLAN_MSI_SINK_BYTES    0x10000u

static bool g_common_maps_ready;
static bool g_maps_ready;
static bool g_pcie2a_maps_ready;
static bool g_power_maps_ready;
static bool g_spmi_rw_mapped;
static bool g_pcie4_up;
static bool g_pcie4_wifi_powered;
static bool g_pcie2a_up;
static bool g_device_ready;
static bool g_nvme_device_ready;
static bool g_initialized;
static sc8280xp_pcie_device_t g_wlan_device;
static sc8280xp_pcie_device_t g_nvme_device;
static uint64_t g_wlan_msi_sink;

static uintptr_t g_parf_va;
static uintptr_t g_phy_va;
static uintptr_t g_dbi_va;
static uintptr_t g_ecam_va;
static uintptr_t g_parf2a_va;
static uintptr_t g_phy2a_va;
static uintptr_t g_dbi2a_va;
static uintptr_t g_ecam2a_va;
static uintptr_t g_tcsr4ln_va;
static uintptr_t g_gpio_va;
static uintptr_t g_gcc_va;
static uintptr_t g_cmd_db_va;
static uintptr_t g_rsc_va;
static uintptr_t g_spmi_core_va;
static uintptr_t g_spmi_cfg_va;
static uintptr_t g_spmi_obs_va;
static uintptr_t g_spmi_rw_va;

static inline uint32_t rd(uintptr_t addr) {
    uint32_t value = *(volatile uint32_t *)(uint64_t)addr;
    __asm__ volatile("dmb sy" ::: "memory");
    return value;
}

static inline uint16_t rd16(uintptr_t addr) {
    uint16_t value = *(volatile uint16_t *)(uint64_t)addr;
    __asm__ volatile("dmb sy" ::: "memory");
    return value;
}

static inline void wr16(uintptr_t addr, uint16_t value) {
    *(volatile uint16_t *)(uint64_t)addr = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void wr(uintptr_t addr, uint32_t value) {
    *(volatile uint32_t *)(uint64_t)addr = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void update(uintptr_t addr, uint32_t clear, uint32_t set) {
    wr(addr, (rd(addr) & ~clear) | set);
}

#define PCIE_LOG_LINE 512u

/* WLAN's deferred-log owner (same ELF on the microkernel profile).  When the
 * WLAN boot window is timing-critical it captures these lines in RAM too so
 * pcie logging cannot delay the BHI doorbell over USB-backed BOOTLOG. */
extern int wcn_log_defer_active(void) __attribute__((weak));
extern void wcn_log_append_raw(const char *s, unsigned bytes)
    __attribute__((weak));

static inline unsigned long long pcie_counter_value(void) {
    unsigned long long value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline unsigned long long pcie_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static uint32_t pcie_now_ms(void) {
    unsigned long long freq = pcie_counter_freq();
    if (freq) {
        return (uint32_t)((pcie_counter_value() * 1000ULL) / freq);
    }
    long ms = mk_monotonic_ms();
    return ms > 0 ? (uint32_t)ms : 0u;
}

static void pcie_log(const char *format, ...) {
    char line[PCIE_LOG_LINE];
    int used = snprintf(line, sizeof(line), "%u:", pcie_now_ms());
    va_list ap;

    if (used < 0) {
        return;
    }
    if (used > (int)sizeof(line) - 1) {
        used = (int)sizeof(line) - 1;
    }
    va_start(ap, format);
    int add = vsnprintf(line + used, sizeof(line) - (size_t)used, format, ap);
    va_end(ap);
    if (add > 0) {
        int room = (int)sizeof(line) - used - 1;
        if (add > room) {
            add = room;
        }
        used += add;
    }
    if (used > 0) {
        if (wcn_log_defer_active && wcn_log_defer_active() &&
            wcn_log_append_raw) {
            wcn_log_append_raw(line, (unsigned)used);
        } else {
            (void)mk_console_write_async(line, (unsigned long)used);
        }
    }
}

static void pcie_delay_us(unsigned microseconds) {
    if (microseconds == 0) {
        return;
    }
    if (microseconds >= 4000u && microseconds <= 20000u &&
        mk_syscall6(MK_SYS_SPIN_DELAY_US, (long)microseconds, 0, 0, 0, 0,
                    0) == 0) {
        return;
    }
    unsigned long long freq = pcie_counter_freq();
    if (freq) {
        unsigned long long want =
            (freq * (unsigned long long)microseconds + 999999ULL) / 1000000ULL;
        if (!want) {
            want = 1;
        }
        unsigned long long start = pcie_counter_value();
        while ((pcie_counter_value() - start) < want) {
            __asm__ volatile("nop");
        }
        return;
    }
    if (microseconds >= 1000u) {
        uint64_t ms = (microseconds + 999u) / 1000u;
        (void)mk_sleep_ticks((unsigned long)ms);
        return;
    }
    volatile unsigned int n = microseconds * 200u;
    while (n--) {
        __asm__ volatile("nop");
    }
}

static int map_window(uint64_t pa, uint32_t size, int noncache,
                      uintptr_t *out) {
    long va;
    if (!pa || !size || (pa & 0xfffULL) || (size & 0xfffu)) {
        return -1;
    }
    va = noncache ? mk_map_noncache(pa, size) : mk_map_device(pa, size);
    if (va <= 0) {
        pcie_log("pcie: map failed pa=%llx size=%x rc=%ld\n",
                (unsigned long long)pa, size, va);
        return -1;
    }
    *out = (uintptr_t)va;
    return 0;
}

static int map_common_registers(void) {
    if (g_common_maps_ready) {
        return 0;
    }
    if (map_window(GCC_PHYS, GCC_SIZE, 0, &g_gcc_va) ||
        map_window(PCIE4_GPIO_PHYS, PCIE4_GPIO_SIZE, 0, &g_gpio_va)) {
        return -1;
    }
    g_common_maps_ready = true;
    return 0;
}

static int map_controller_registers(void) {
    if (g_maps_ready) {
        return 0;
    }
    if (map_common_registers() ||
        map_window(PCIE4_PARF_PHYS, PCIE4_PARF_SIZE, 0, &g_parf_va) ||
        map_window(PCIE4_PHY_PHYS, PCIE4_PHY_SIZE, 0, &g_phy_va) ||
        map_window(PCIE4_DBI_PHYS, PCIE4_DBI_SIZE, 0, &g_dbi_va)) {
        return -1;
    }
    g_maps_ready = true;
    pcie_log("pcie: controller windows mapped parf=%lx phy=%lx dbi=%lx\n",
            (unsigned long)g_parf_va, (unsigned long)g_phy_va,
            (unsigned long)g_dbi_va);
    return 0;
}

static int map_pcie2a_registers(void) {
    if (g_pcie2a_maps_ready) {
        return 0;
    }
    if (map_common_registers() ||
        map_window(PCIE2A_PARF_PHYS, PCIE4_PARF_SIZE, 0, &g_parf2a_va) ||
        map_window(PCIE2A_PHY_PHYS, PCIE2A_PHY_SIZE, 0, &g_phy2a_va) ||
        map_window(PCIE2A_DBI_PHYS, PCIE4_DBI_SIZE, 0, &g_dbi2a_va) ||
        map_window(PCIE2A_TCSR_PHYS, PCIE2A_TCSR_SIZE, 0, &g_tcsr4ln_va)) {
        return -1;
    }
    g_pcie2a_maps_ready = true;
    pcie_log("pcie: PCIe2A windows mapped parf=%lx phy=%lx dbi=%lx\n",
            (unsigned long)g_parf2a_va, (unsigned long)g_phy2a_va,
            (unsigned long)g_dbi2a_va);
    return 0;
}

static int map_power_registers(void) {
    if (g_power_maps_ready) {
        return 0;
    }
    if (map_window(PCIE4_CMD_DB_PHYS, CMD_DB_SIZE, 1, &g_cmd_db_va) ||
        map_window(PCIE4_RSC_PHYS, RSC_SIZE, 0, &g_rsc_va) ||
        map_window(PCIE4_SPMI_CORE_PHYS, 0x4000, 0, &g_spmi_core_va) ||
        map_window(PCIE4_SPMI_CFG_PHYS, 0x4000, 0, &g_spmi_cfg_va) ||
        map_window(PCIE4_SPMI_OBS_PHYS, SPMI_OBS_SIZE, 0, &g_spmi_obs_va)) {
        return -1;
    }
    g_power_maps_ready = true;
    return 0;
}

/* ---- TLMM GPIO helpers -------------------------------------------------- */

static inline uintptr_t gpio_reg(unsigned global_gpio) {
    if (global_gpio < 128u) {
        return g_gpio_va + (uintptr_t)global_gpio * 0x1000u;
    }
    return g_gpio_va + (uintptr_t)(global_gpio - 128u) * 0x1000u;
}

static void perst(bool deassert) {
    uintptr_t gpio = gpio_reg(141);
    update(gpio + 4, BIT(1), deassert ? BIT(1) : 0);
    /* Pull disable, GPIO mode, output enable. */
    update(gpio, 0x3fu | BIT(9), 0x200u);
}

static void configure_link_pins(void) {
    uintptr_t wake = gpio_reg(139);
    uintptr_t clkreq = gpio_reg(140);
    /* GPIO139 WAKE#: GPIO input, pull-up. */
    update(wake, 0x3fu | BIT(9), 0x3u);
    /* GPIO140 CLKREQ#: pcie4_clkreq mux (1), pull-up, input. */
    update(clkreq, 0x3fu | BIT(9), 0x7u);
}

static void radio_set(unsigned pin, bool on) {
    uintptr_t gpio = gpio_reg(pin);
    if (on) {
        update(gpio + 4, 0, BIT(1));
    } else {
        update(gpio + 4, BIT(1), 0);
    }
    update(gpio, 0x3fu | BIT(9), 0x200u);
}

static int radio_disable(void) {
    /* Active-low W_DISABLE pins (WLAN_EN=134, BT_EN=133). */
    radio_set(133, false);
    radio_set(134, false);
    return 0;
}

static int radio_enable(void) {
    /* Latch high before switching the pad to output. SWCTRL=132 high keeps
     * the shared radio control path enabled on Gaokun3. */
    radio_set(132, true);
    radio_set(133, true);
    radio_set(134, true);
    pcie_delay_us(100000);
    for (unsigned pin = 133; pin <= 134; pin++) {
        if (!(rd(gpio_reg(pin) + 4) & BIT(1))) {
            return -1;
        }
    }
    return 0;
}

/* ---- RPMh ---------------------------------------------------------------- */

static uint16_t cmd_db16(uint32_t offset) {
    uint32_t value = rd(g_cmd_db_va + (offset & ~3u));
    return (uint16_t)((value >> ((offset & 2u) * 8u)) & 0xffffu);
}

static uint32_t cmd_db_resource(const char *name) {
    size_t name_len = strlen(name);
    if (name_len > 8) {
        return 0;
    }
    if (rd(g_cmd_db_va + 4) != CMD_DB_MAGIC) {
        return 0;
    }
    for (unsigned bank = 0; bank < CMD_DB_MAX_SLAVES; bank++) {
        unsigned header = CMD_DB_RSC_OFFSET + bank * CMD_DB_RSC_SIZE;
        if (!cmd_db16(header)) {
            break;
        }
        unsigned start = CMD_DB_DATA_OFFSET + cmd_db16(header + 2);
        unsigned count = cmd_db16(header + 6);
        if (start >= CMD_DB_SIZE ||
            count > (CMD_DB_SIZE - start) / CMD_DB_ENTRY_SIZE) {
            return 0;
        }
        for (unsigned i = 0; i < count; i++) {
            unsigned entry = start + i * CMD_DB_ENTRY_SIZE;
            unsigned j;
            for (j = 0; j < 8; j++) {
                uint32_t value = rd(g_cmd_db_va + (entry + (j & ~3u)));
                unsigned char expected =
                    j < name_len ? (unsigned char)name[j] : 0;
                if (((value >> ((j & 3u) * 8u)) & 0xffu) != expected) {
                    break;
                }
            }
            if (j == 8) {
                return rd(g_cmd_db_va + entry + 16);
            }
        }
    }
    return 0;
}

struct rpmh_layout {
    uint32_t control;
    uint32_t status;
    uint32_t cmd_enable;
    uint32_t msg;
};
static struct rpmh_layout g_rpmh_layout;

static int rpmh_init_layout(void) {
    uint32_t id = rd(g_rsc_va);
    unsigned major = (id >> 16) & 0xffu;
    if (major == 2) {
        g_rpmh_layout.control = 0x14;
        g_rpmh_layout.status = 0x18;
        g_rpmh_layout.cmd_enable = 0x1c;
        g_rpmh_layout.msg = 0x30;
        return 0;
    }
    if (major == 3) {
        g_rpmh_layout.control = 0x24;
        g_rpmh_layout.status = 0x28;
        g_rpmh_layout.cmd_enable = 0x2c;
        g_rpmh_layout.msg = 0x34;
        return 0;
    }
    pcie_log("pcie: unsupported RPMh RSC id=%08x\n", id);
    return -1;
}

static uintptr_t rpmh_tcs_reg(uint32_t offset) {
    return g_rsc_va + RSC_TCS_OFFSET + offset;
}

static int rpmh_sync_reg(uintptr_t address, uint32_t value) {
    wr(address, value);
    for (unsigned i = 0; i < 1000; i++) {
        if (rd(address) == value) {
            return 0;
        }
        pcie_delay_us(1000);
    }
    return -1;
}

static int rpmh_write_owned(uint32_t address, uint32_t value) {
    uintptr_t tcs = rpmh_tcs_reg(0);
    uintptr_t msg = tcs + g_rpmh_layout.msg;
    uintptr_t irq_enable = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_ENABLE;
    uintptr_t irq_status = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_STATUS;
    uintptr_t irq_clear = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_CLEAR;
    uint32_t saved_msg[3] = {rd(msg), rd(msg + 4), rd(msg + 8)};
    uint32_t saved_irq = rd(irq_enable);
    uint32_t control = rd(tcs + g_rpmh_layout.control);
    uint32_t status = rd(tcs + g_rpmh_layout.status);
    uint32_t cmd_enable = rd(tcs + g_rpmh_layout.cmd_enable);
    uint32_t stale_irq;

    if (!(status & 1u)) {
        pcie_log("pcie: RPMh vote TCS not idle status=%08x addr=%08x\n",
                status, address);
        return -1;
    }
    /* UEFI may hand off TCS0 with the AMC enable/trigger latch still set
     * even though the TCS is idle (status bit 0).  Clear the two latched
     * bits in the same order as qcom-rpmh writers before submitting. */
    if (control & (BIT(16) | BIT(24))) {
        pcie_log("pcie: RPMh stale control=%08x addr=%08x, normalizing\n",
                control, address);
        if (control & BIT(24)) {
            control &= ~BIT(24);
            if (rpmh_sync_reg(tcs + g_rpmh_layout.control, control)) {
                pcie_log("pcie: RPMh cannot clear trigger control=%08x\n",
                        rd(tcs + g_rpmh_layout.control));
                return -1;
            }
        }
        if (control & BIT(16)) {
            control &= ~BIT(16);
            if (rpmh_sync_reg(tcs + g_rpmh_layout.control, control)) {
                pcie_log("pcie: RPMh cannot clear enable control=%08x\n",
                        rd(tcs + g_rpmh_layout.control));
                return -1;
            }
        }
    }
    uint32_t idle_control = control & ~(BIT(16) | BIT(24));
    stale_irq = rd(irq_status);
    if (stale_irq & 1u) {
        wr(irq_clear, 1u);
        for (unsigned i = 0; i < 1000 && (rd(irq_status) & 1u); i++) {
            pcie_delay_us(1000);
        }
        if (rd(irq_status) & 1u) {
            pcie_log("pcie: RPMh stale IRQ cannot clear status=%08x\n",
                    rd(irq_status));
            return -1;
        }
    }
    if (cmd_enable) {
        if (rpmh_sync_reg(tcs + g_rpmh_layout.cmd_enable, 0)) {
            return -1;
        }
    }
    if (rpmh_sync_reg(tcs + g_rpmh_layout.control, idle_control)) {
        return -1;
    }
    wr(irq_clear, 1u);
    wr(irq_enable, saved_irq | 1u);
    wr(msg, 0x00010108u);
    wr(msg + 4, address);
    wr(msg + 8, value);
    if (rpmh_sync_reg(tcs + g_rpmh_layout.cmd_enable, 1) ||
        rpmh_sync_reg(tcs + g_rpmh_layout.control, idle_control | BIT(16))) {
        pcie_log("pcie: RPMh vote command sync failed addr=%08x\n", address);
        return -1;
    }
    wr(tcs + g_rpmh_layout.control, idle_control | BIT(16) | BIT(24));
    for (unsigned i = 0; i < 2000 && !(rd(irq_status) & 1u); i++) {
        pcie_delay_us(1000);
    }
    if (!(rd(irq_status) & 1u)) {
        pcie_log("pcie: RPMh vote IRQ timeout addr=%08x value=%u "
                "irq_status=%08x cmd_status=%08x\n",
                address, value, rd(irq_status), rd(msg + 12));
        return -1;
    }
    if (rpmh_sync_reg(tcs + g_rpmh_layout.control, idle_control | BIT(16)) ||
        rpmh_sync_reg(tcs + g_rpmh_layout.control, idle_control) ||
        rpmh_sync_reg(tcs + g_rpmh_layout.cmd_enable, 0)) {
        pcie_log("pcie: RPMh cleanup failed addr=%08x\n", address);
        return -1;
    }
    wr(msg, saved_msg[0]);
    wr(msg + 4, saved_msg[1]);
    wr(msg + 8, saved_msg[2]);
    wr(irq_enable, saved_irq);
    wr(irq_clear, 1u);
    for (unsigned i = 0; i < 1000; i++) {
        if (!(rd(irq_status) & 1u) && (rd(tcs + g_rpmh_layout.status) & 1u)) {
            return 0;
        }
        pcie_delay_us(1000);
    }
    return -1;
}

static int rpmh_write(uint32_t address, uint32_t value) {
    /* OS-Anything SC8280XP currently has no other RPMh TCS0 client. */
    return rpmh_write_owned(address, value);
}

static int rpmh_supply(const char *name, unsigned millivolts) {
    uint32_t address = cmd_db_resource(name);
    if (!address || (address & 15u) || (address >> 16) != 4u) {
        pcie_log("pcie: RPMh resource %s unavailable (%08x)\n", name, address);
        return -1;
    }
    if (rpmh_write(address, millivolts) || rpmh_write(address + 8, 7) ||
        rpmh_write(address + 4, 1)) {
        return -1;
    }
    pcie_log("pcie: RPMh rail %s=%umV enabled\n", name, millivolts);
    return 0;
}

/* ---- SPMI / PMR735a E-key 3V3 ------------------------------------------- */

static int spmi_byte(unsigned apid, unsigned address, int value) {
    uintptr_t base = value < 0 ? g_spmi_obs_va + apid * 0x80u : g_spmi_rw_va;
    if (value >= 0) {
        wr(base + 0x10, (unsigned)value);
    }
    wr(base, (value < 0 ? BIT(27) : 0) | ((address & 0xffu) << 4));
    for (unsigned i = 0; i < 1000; i++) {
        uint32_t status = rd(base + 8);
        if (status & 1u) {
            if (status & 14u) {
                return -1;
            }
            return value < 0 ? (int)(rd(base + 0x18) & 0xffu) : 0;
        }
        pcie_delay_us(10);
    }
    return -1;
}

static int ekey_apid(void) {
    if (map_power_registers()) {
        return -1;
    }
    uint32_t count = rd(g_spmi_core_va + 4) & 0x7ffu;
    if (!count || count > 512) {
        return -1;
    }
    for (unsigned i = 0; i < count; i++) {
        uint32_t value = rd(g_spmi_core_va + 0x900 + 4 * i);
        if (value && ((value >> 8) & 0xfffu) == 0x488u &&
            (rd(g_spmi_cfg_va + 0x2700 + 4 * i) & 7u) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int ekey_3v3_set(bool on) {
    int apid = ekey_apid();
    if (apid < 0) {
        return -1;
    }
    if (!g_spmi_rw_mapped) {
        uint64_t pa = PCIE4_SPMI_RW_BASE + (uint64_t)apid * 0x10000ULL;
        if (map_window(pa, SPMI_RW_SIZE, 0, &g_spmi_rw_va)) {
            return -1;
        }
        g_spmi_rw_mapped = true;
    }
    int subtype = spmi_byte((unsigned)apid, 5, -1);
    int enable = spmi_byte((unsigned)apid, 0x46, -1);
    if (subtype < 0 || enable < 0) {
        return -1;
    }
    if (!((subtype >= 0x10 && subtype <= 0x15) || subtype == 1 ||
          subtype == 5 || subtype == 9 || subtype == 13)) {
        return -1;
    }
    if (on && subtype >= 0x10 && subtype <= 0x15) {
        if (spmi_byte((unsigned)apid, 0x44, 0x80) ||
            spmi_byte((unsigned)apid, 0x40, 1)) {
            return -1;
        }
    } else if (on && (subtype == 1 || subtype == 5 || subtype == 9 ||
                      subtype == 13)) {
        if (spmi_byte((unsigned)apid, 0x40, 0x11)) {
            return -1;
        }
    }
    if (spmi_byte((unsigned)apid, 0x44, on ? 0x80 : 0)) {
        return -1;
    }
    if (on && spmi_byte((unsigned)apid, 0x46, enable | 0x80)) {
        return -1;
    }
    pcie_delay_us(on ? 3000 : 1000);
    pcie_log("pcie: E-key 3V3 %s PMR735a APID=%d\n",
            on ? "enabled" : "disabled", apid);
    return 0;
}

static int prepare_ekey_power(void) {
    pcie_log("pcie: PCIe4 Wi-Fi power preflight begin\n");
    if (radio_disable() || ekey_3v3_set(false)) {
        pcie_log("pcie: power preflight failed: E-key 3V3 off\n");
        return -1;
    }
    pcie_delay_us(100000);
    if (ekey_3v3_set(true)) {
        pcie_log("pcie: power preflight failed: E-key 3V3 on\n");
        return -1;
    }
    pcie_delay_us(10000);
    if (map_power_registers() || rpmh_init_layout()) {
        pcie_log("pcie: power preflight failed: RPMh layout\n");
        return -1;
    }
    if (rpmh_supply("smpb10", 1800) || rpmh_supply("smpb11", 1272) ||
        rpmh_supply("smpb12", 984) || rpmh_supply("ldod4", 1200) ||
        rpmh_supply("ldod6", 880)) {
        pcie_log("pcie: power preflight failed: PHY rails\n");
        return -1;
    }
    pcie_log("pcie: PHY rails ready\n");
    return 0;
}

/* ---- controller / PHY / link -------------------------------------------- */

static int wait_bits(uintptr_t addr, uint32_t mask, uint32_t wanted,
                     unsigned timeout_ms) {
    uint64_t end = (uint64_t)mk_monotonic_ms() + timeout_ms;
    for (;;) {
        if ((rd(addr) & mask) == wanted) {
            return 0;
        }
        if ((uint64_t)mk_monotonic_ms() >= end) {
            return -1;
        }
        pcie_delay_us(1000);
    }
}

static int rcg(unsigned offset, uint32_t config) {
    update(g_gcc_va + offset, 0, BIT(1));
    wr(g_gcc_va + offset + 4, config);
    update(g_gcc_va + offset, 0, BIT(0));
    return wait_bits(g_gcc_va + offset, BIT(0), 0, 100);
}

static int configure_outbound_atu_at(uintptr_t dbi, unsigned index,
                                     uint64_t cpu, uint64_t pci,
                                     uint64_t size, uint32_t type) {
    uintptr_t atu = dbi + DBI_ATU_BASE + index * 0x200u;
    uint64_t limit = cpu + size - 1;
    wr(atu + 0x08, (uint32_t)cpu);
    wr(atu + 0x0c, (uint32_t)(cpu >> 32));
    wr(atu + 0x10, (uint32_t)limit);
    wr(atu + 0x14, (uint32_t)pci);
    wr(atu + 0x18, (uint32_t)(pci >> 32));
    wr(atu + 0x20, (uint32_t)(limit >> 32));
    wr(atu + 0x00, type | ((limit >> 32) != (cpu >> 32) ? BIT(13) : 0));
    wr(atu + 0x04, BIT(31) | ((type == 4u || type == 5u) ? BIT(28) : 0));
    return wait_bits(atu + 0x04, BIT(31), BIT(31), 100);
}

static int configure_outbound_atu(unsigned index, uint64_t cpu, uint64_t pci,
                                  uint64_t size, uint32_t type) {
    return configure_outbound_atu_at(g_dbi_va, index, cpu, pci, size, type);
}

static uint8_t find_cap(uintptr_t cfg, uint8_t wanted) {
    uint8_t cap = (uint8_t)(rd(cfg + PCI_CAP_PTR) & 0xfcu);
    for (unsigned n = 0; n < 48 && cap >= 0x40; n++) {
        uint32_t value = rd(cfg + cap);
        if ((value & 0xffu) == wanted) {
            return cap;
        }
        cap = (uint8_t)((value >> 8) & 0xfcu);
    }
    return 0;
}

static uint8_t find_pcie_cap(uintptr_t cfg) {
    return find_cap(cfg, PCI_CAP_ID_EXP);
}

static uint16_t find_ext_cap_cfg(uintptr_t cfg, uint16_t wanted) {
    unsigned off = 0x100;
    for (unsigned n = 0; n < 64 && off >= 0x100u && off < 0x1000u; n++) {
        uint32_t h = rd(cfg + off);
        if (h == 0 || h == 0xffffffffu) {
            return 0;
        }
        if ((h & 0xffffu) == wanted) {
            return (uint16_t)off;
        }
        off = (h >> 20) & 0xffcu;
    }
    return 0;
}

static uint16_t find_ext_serial_cap(uintptr_t cfg) {
    return find_ext_cap_cfg(cfg, PCI_EXT_CAP_ID_SERIAL);
}

static int root_link_up_at(uintptr_t dbi) {
    uint8_t cap = find_pcie_cap(dbi);
    if (!cap) {
        return 0;
    }
    return !!((rd(dbi + cap + 0x10) >> 16) & LINK_DLL_ACTIVE);
}

static int root_link_up(void) {
    return root_link_up_at(g_dbi_va);
}

static void configure_root_at(uintptr_t parf, uintptr_t dbi,
                              uint64_t dbi_pa, unsigned generation,
                              unsigned subordinate, unsigned max_width) {
    uint8_t cap;
    /* Match the proven Gaokun3/q8b-pcie RC layout: DBI/ATU bases at
     * 0x350/0x634 and the high-half slave size pair 0/0x80000000. */
    wr(parf + 0x350u, (uint32_t)dbi_pa);
    wr(parf + 0x354u, (uint32_t)(dbi_pa >> 32));
    wr(parf + 0x634u, (uint32_t)(dbi_pa + DBI_ATU_BASE));
    wr(parf + 0x638u, (uint32_t)((dbi_pa + DBI_ATU_BASE) >> 32));
    wr(parf + PARF_SLV_ADDR_SIZE, 0);
    wr(parf + PARF_SLV_ADDR_SIZE_HI, 0x80000000u);
    wr(parf + PARF_DEVICE_TYPE, 4);
    update(parf + PARF_NO_SNOOP_OVERRIDE, 0, BIT(1) | BIT(3));

    /* SC8280XP is SM8450-derived: hardware defaults to BDF->SID bypass.
     * Linux only clears bypass when an iommu-map exists; pcie4 has none,
     * so keep bypass enabled so the endpoint uses its raw BDF as SID.  A
     * full reset may restore bypass=0 while the QHEE-owned table reads as
     * zero, which would make inbound DMA use SID 0. */
    uint32_t sidcfg = rd(parf + PARF_BDF_TO_SID_CFG);
    wr(parf + PARF_BDF_TO_SID_CFG, sidcfg | PARF_BDF_TO_SID_BYPASS);
    pcie_log("pcie: PARF sidcfg=%x->%x sidoff=%x trans=%x nosnoop=%x\n",
            sidcfg, rd(parf + PARF_BDF_TO_SID_CFG),
            rd(parf + PARF_SID_OFFSET),
            rd(parf + PARF_BDF_TRANSLATE_CFG),
            rd(parf + PARF_NO_SNOOP_OVERRIDE));
    pcie_log("pcie: PARF sidtab=%x/%x/%x/%x\n",
            rd(parf + PARF_BDF_TO_SID_TABLE + 0x15u * 4u),
            rd(parf + PARF_BDF_TO_SID_TABLE),
            rd(parf + PARF_BDF_TO_SID_TABLE + 4u),
            rd(parf + PARF_BDF_TO_SID_TABLE + 8u));

    update(dbi + DBI_RO_WR_EN, 0, 1);
    update(dbi + 0x710, 0x3f0000u | BIT(7),
           ((max_width ? 2u * max_width - 1u : 1u) << 16) | BIT(5));
    update(dbi + 0x80c, 0x1f00u, BIT(8) | BIT(17));
    update(dbi + 0x8, 0xffffff00u, 0x06040000u);
    wr(dbi + 0x18, subordinate > 1 ? 0x00ff0100u : 0x00010100u);
    cap = find_pcie_cap(dbi);
    if (cap) {
        update(dbi + cap + 0x0c, 0xfu | BIT(10), generation);
        if (max_width) {
            update(dbi + cap + 0x0c, 0x3fu << 4, max_width << 4);
        }
        wr(dbi + cap + 0x10, (rd(dbi + cap + 0x10) & 0xffffu) & ~3u);
        wr(dbi + cap + 0x30,
           (rd(dbi + cap + 0x30) & 0xffffu & ~0xfu) | generation);
    }
    /* Disable ASPM L0s/L1 for the WCN6855 link. */
    if (cap) {
        update(dbi + cap + 0x10, 3u, 0);
        uint16_t devctl = rd16(dbi + cap + 0x08);
        wr16(dbi + cap + 0x08,
             (uint16_t)((devctl & ~PCIE_DEVCTL_128_512_MASK) |
                        PCIE_DEVCTL_MPS_128_MRRS_512));
        pcie_log("pcie: root devctl=%x->%x linkctl=%x linksta=%x\n",
                devctl, rd16(dbi + cap + 0x08),
                rd16(dbi + cap + 0x10), rd16(dbi + cap + 0x12));
        uint16_t l1ss = find_ext_cap_cfg(dbi, PCIE_EXT_CAP_ID_L1SS);
        if (l1ss) {
            uint32_t c1 = rd(dbi + l1ss + 0x08u);
            wr(dbi + l1ss + 0x08u, c1 & ~0x0fu);
            pcie_log("pcie: root l1ss cap=%x ctl1=%x->%x\n", l1ss, c1,
                    rd(dbi + l1ss + 0x08u));
        }
        uint16_t aer = find_ext_cap_cfg(dbi, PCIE_EXT_CAP_ID_AER);
        if (aer) {
            uint32_t st = rd(dbi + aer + 0x04u);
            pcie_log("pcie: root aer cap=%x uncor=%08x cor=%08x\n", aer, st,
                    rd(dbi + aer + 0x10u));
            wr(dbi + aer + 0x04u, st);
            wr(dbi + aer + 0x08u, 0xffffffffu);
            wr(dbi + aer + 0x10u, rd(dbi + aer + 0x10u));
            wr(dbi + aer + 0x14u, 0xffffffffu);
            wr(dbi + aer + 0x2cu, 0);
            wr(dbi + aer + 0x30u, rd(dbi + aer + 0x30u));
        }
    }
    update(dbi + DBI_RO_WR_EN, 1, 0);
}

static void configure_equalization(uintptr_t dbi, unsigned generation) {
    uint32_t reg;

    if (generation < 3) {
        return;
    }
    update(dbi + DBI_RO_WR_EN, 0, 1);
    for (unsigned rate = 0; rate <= 2; rate++) {
        reg = rd(dbi + GEN3_RELATED_OFF);
        reg &= ~GEN3_RELATED_OFF_ZRXDC_NONCOMPL;
        reg &= ~GEN3_RELATED_OFF_RATE_SHADOW_MASK;
        reg |= rate << 24;
        wr(dbi + GEN3_RELATED_OFF, reg);

        reg = rd(dbi + GEN3_EQ_FB_MODE_DIR_CHANGE_OFF);
        reg &= ~(GEN3_EQ_FB_T_MIN_PHASE23 | GEN3_EQ_FB_N_EVALS |
                 GEN3_EQ_FB_MAX_PRE_CURSOR_DELTA |
                 GEN3_EQ_FB_MAX_POST_CURSOR_DELTA);
        reg |= 1u | (0xdu << 8) | (5u << 16) | (5u << 24);
        wr(dbi + GEN3_EQ_FB_MODE_DIR_CHANGE_OFF, reg);

        reg = rd(dbi + GEN3_EQ_CONTROL_OFF);
        reg &= ~(GEN3_EQ_CONTROL_FB_MODE |
                 GEN3_EQ_CONTROL_PHASE23_EXIT |
                 GEN3_EQ_CONTROL_FOM_INC_INITIAL |
                 GEN3_EQ_CONTROL_PSET_REQ_VEC);
        wr(dbi + GEN3_EQ_CONTROL_OFF, reg);
    }
    update(dbi + DBI_RO_WR_EN, 1, 0);
}

static int pcie4_clear_flush(void) {
    if (!(rd(g_parf_va + PARF_LTSSM) & FLUSH_MODE)) {
        return 0;
    }
    if (wait_bits(g_parf_va + PARF_STATUS, FLUSH_COMPLETED,
                  FLUSH_COMPLETED, 100)) {
        pcie_log("pcie: flush drain not observed ltssm=%08x status=%08x\n",
                rd(g_parf_va + PARF_LTSSM), rd(g_parf_va + PARF_STATUS));
    }
    update(g_parf_va + PARF_LTSSM, 0, SW_CLEAR_FLUSH_MODE);
    if (wait_bits(g_parf_va + PARF_LTSSM, FLUSH_MODE, 0, 100)) {
        pcie_log("pcie: FLUSH_MODE clear timeout ltssm=%08x\n",
                rd(g_parf_va + PARF_LTSSM));
        return -1;
    }
    pcie_log("pcie: stale FLUSH_MODE cleared\n");
    return 0;
}

static int pcie4_bringup_attempt(unsigned generation) {
    g_pcie4_wifi_powered = false;
    configure_link_pins();
    pcie_log("pcie: asserting PERST before Wi-Fi power\n");
    perst(false);
    if (prepare_ekey_power()) {
        return -2;
    }
    if (radio_enable()) {
        pcie_log("pcie: power preflight failed: radio enable\n");
        return -2;
    }
    pcie_delay_us(200000);
    g_pcie4_wifi_powered = true;
    pcie_log("pcie: Wi-Fi power preflight complete, endpoint settled\n");

    update(g_gcc_va + 0x52128, BIT(6), 0);
    if (wait_bits(g_gcc_va + 0x6b004, BIT(31), BIT(31), 100)) {
        return -3;
    }
    update(g_gcc_va + 0x6b004, 0, BIT(11));
    if (rcg(0x6b064, 1) || rcg(0x6b044, 0x605)) {
        return -3;
    }
    update(g_gcc_va + 0x52000, 0, BIT(12) | BIT(19) | BIT(22));
    update(g_gcc_va + 0x52008, 0, BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(5));
    update(g_gcc_va + 0x52018, 0, BIT(13));
    update(g_gcc_va + 0x52020, 0, BIT(10));
    update(g_gcc_va + 0x8c030, 0, BIT(0));
    if (wait_bits(g_gcc_va + 0x6b024, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x6b028, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x6b040, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x8c030, BIT(31), 0, 100)) {
        return -3;
    }
    pcie_log("pcie: GCC clocks ready\n");

    perst(false);
    update(g_gcc_va + 0x6b300, 0, 1);
    update(g_gcc_va + 0x6b000, 0, 1);
    pcie_delay_us(1000);
    update(g_gcc_va + 0x6b300, 1, 0);
    update(g_gcc_va + 0x6b000, 1, 0);
    pcie_delay_us(1000);
    if (pcie4_clear_flush()) {
        goto fail;
    }
    wr(g_parf_va + PARF_DEVICE_TYPE, 4);
    update(g_parf_va + PARF_PHY_CTRL, 1, 0);
    wr(g_parf_va + 0x350u, (uint32_t)PCIE4_DBI_PHYS);
    wr(g_parf_va + 0x354u, (uint32_t)(PCIE4_DBI_PHYS >> 32));
    wr(g_parf_va + 0x634u,
       (uint32_t)(PCIE4_DBI_PHYS + DBI_ATU_BASE));
    wr(g_parf_va + 0x638u,
       (uint32_t)((PCIE4_DBI_PHYS + DBI_ATU_BASE) >> 32));
    wr(g_parf_va + PARF_SLV_ADDR_SIZE, 0);
    wr(g_parf_va + PARF_SLV_ADDR_SIZE_HI, 0x80000000u);
    update(g_parf_va + PARF_SYS_CTRL, BIT(29), 0);
    update(g_parf_va + PARF_MHI_RESET_CTRL, 0, BIT(4));
    update(g_parf_va + PARF_PM_CTRL, BIT(5), 0);
    update(g_parf_va + PARF_AXI_MSTR_WR_ADDR_HALT_V2, 0, BIT(31));
    update(g_parf_va + PARF_NO_SNOOP_OVERRIDE, 0, BIT(1) | BIT(3));

    update(g_gcc_va + 0x6b308, 0, 1);
    update(g_gcc_va + 0x6b30c, 0, 1);
    pcie_delay_us(1000);
    update(g_gcc_va + 0x6b308, 1, 0);
    pcie_delay_us(1000);
    pcie_log("pcie: PHY reset released\n");

    uintptr_t phy = g_phy_va;
    uintptr_t pcs = g_phy_va + 0x200;
    update(pcs + 0x40, BIT(0) | BIT(1), BIT(0) | BIT(1));
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie_phy_values); i++) {
        wr(phy + q8b_pcie_phy_values[i].offset,
           q8b_pcie_phy_values[i].value);
    }
    update(g_gcc_va + 0x6b05c, BIT(0) | BIT(1), 0);
    update(g_gcc_va + 0x52008, 0, BIT(4));
    update(g_gcc_va + 0x52018, 0, BIT(16));
    update(g_gcc_va + 0x6b30c, 1, 0);
    update(pcs, 1, 0);
    update(pcs + 0x44, 0, BIT(0) | BIT(1));
    pcie_delay_us(1000);
    if (wait_bits(pcs + 0x14, BIT(6), 0, 1000)) {
        pcie_log("pcie: PHY ready timeout status=%08x\n", rd(pcs + 0x14));
        goto fail;
    }
    pcie_log("pcie: PHY ready\n");

    if (!find_pcie_cap(g_dbi_va)) {
        pcie_log("pcie: DBI capability missing\n");
        goto fail;
    }
    configure_root_at(g_parf_va, g_dbi_va, PCIE4_DBI_PHYS, generation, 1, 0);
    if (configure_outbound_atu(0, 0x400100000ULL, 0, 0x100000, 4) ||
        configure_outbound_atu(1, 0x400200000ULL, 0, 0x600000, 5) ||
        configure_outbound_atu(2, PCIE4_MEM32_PHY, PCIE4_MEM32_BUS,
                               PCIE4_MEM32_SIZE, 0) ||
        configure_outbound_atu(3, PCIE4_MEM64_PHY, PCIE4_MEM64_PHY,
                               PCIE4_MEM64_SIZE, 0)) {
        pcie_log("pcie: outbound ATU configuration failed\n");
        goto fail;
    }
    /* The proven Gaokun3 pcie.drv leaves all inbound iATU windows disabled
     * after reset and relies on the PARF direct inbound path. */
    (void)pcie_set_inbound_window(1, 0, 0, 0);
    (void)pcie_set_inbound_window(2, 0, 0, 0);
    (void)pcie_set_inbound_window(3, 0, 0, 0);
    (void)pcie_set_inbound_window(4, 0, 0, 0);
    pcie_delay_us(100000);
    perst(true);
    pcie_delay_us(100000);
    update(g_parf_va + PARF_LTSSM, 0, LTSSM_ENABLE);
    pcie_log("pcie: LTSSM enabled, waiting for link\n");
    {
        uint8_t cap = find_pcie_cap(g_dbi_va);
        int link_wait = cap ? wait_bits(g_dbi_va + cap + 0x10,
                                        LINK_DLL_ACTIVE << 16,
                                        LINK_DLL_ACTIVE << 16,
                                        PCIE_LINK_TIMEOUT_MS)
                            : -1;
        if (!cap || link_wait) {
            pcie_log("pcie: link timeout ltssm=%08x debug=%08x/%08x "
                    "phy=%08x rx-sigdet=%08x clkreq=%08x wake=%08x "
                    "perst=%08x radios=%08x/%08x/%08x\n",
                    rd(g_parf_va + PARF_LTSSM), rd(g_dbi_va + 0x728),
                    rd(g_dbi_va + 0x72c), rd(pcs + 0x14), rd(phy + 0x11e4),
                    rd(gpio_reg(140) + 4), rd(gpio_reg(139) + 4),
                    rd(gpio_reg(141) + 4), rd(gpio_reg(132) + 4),
                    rd(gpio_reg(133) + 4), rd(gpio_reg(134) + 4));
            goto fail;
        }
    }
    g_pcie4_up = true;
    pcie_log("pcie: PCIe4 link up\n");
    return 0;

fail:
    g_pcie4_up = false;
    g_pcie4_wifi_powered = false;
    pcie_log("pcie: PCIe4 link training failed\n");
    return -4;
}

static int start_pcie4(unsigned generation) {
    if (generation < 1 || generation > 2 || map_controller_registers()) {
        return -1;
    }
    if (g_pcie4_up) {
        return 0;
    }
    for (unsigned attempt = 1; attempt <= PCIE4_TRAIN_ATTEMPTS; attempt++) {
        int rc = pcie4_bringup_attempt(generation);
        if (rc == 0) {
            return 0;
        }
        if (attempt < PCIE4_TRAIN_ATTEMPTS) {
            pcie_log("pcie: attempt %u/%u failed rc=%d, retrying\n", attempt,
                    PCIE4_TRAIN_ATTEMPTS, rc);
            pcie_delay_us(200000);
        }
    }
    pcie_log("pcie: PCIe4 link training failed after %u attempts\n",
            PCIE4_TRAIN_ATTEMPTS);
    (void)ekey_3v3_set(true);
    (void)radio_enable();
    return -4;
}

int sc8280xp_pcie_power_on(unsigned max_generation) {
    if (g_pcie4_up) {
        return 0;
    }
    return start_pcie4(max_generation);
}

/* ---- PCIe2A (NVMe M.2 slot) bring-up ------------------------------------ */

static void pcie2a_perst(bool deassert) {
    uintptr_t gpio = gpio_reg(143);
    update(gpio + 4, BIT(1), deassert ? BIT(1) : 0);
    update(gpio, 0x3fu | (7u << 6) | BIT(9), 0x80u | 0x200u);
}

static void pcie2a_configure_pins(void) {
    uintptr_t clkreq = gpio_reg(142);
    uintptr_t wake = gpio_reg(145);
    update(clkreq, 0x3fu | (7u << 6) | BIT(9), 0x80u | 0x6u);
    update(wake, 0x3fu | (7u << 6) | BIT(9), 0x80u | 0x2u);
}

static void pcie2a_nvme_regulator(bool on) {
    uintptr_t gpio = gpio_reg(135);
    update(gpio + 4, BIT(1), on ? BIT(1) : 0);
    update(gpio, 0x3fu | (7u << 6) | BIT(9), 0x80u | 0x200u);
}

static bool pcie2a_four_lane(void) {
    if (!g_tcsr4ln_va) {
        return false;
    }
    return (rd(g_tcsr4ln_va + PCIE2A_TCSR_CONFIG_SEL) & BIT(0)) != 0;
}

static void pcie2a_phy_port_init(uintptr_t phy, bool four_lane) {
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie3a_serdes_values); i++) {
        wr(phy + q8b_pcie3a_serdes_values[i].offset,
           q8b_pcie3a_serdes_values[i].value);
    }
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie3a_tx_values); i++) {
        wr(phy + q8b_pcie3a_tx_values[i].offset,
           q8b_pcie3a_tx_values[i].value);
        wr(phy + 0x800 + q8b_pcie3a_tx2_values[i].offset,
           q8b_pcie3a_tx2_values[i].value);
    }
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie3a_rx_values); i++) {
        wr(phy + q8b_pcie3a_rx_values[i].offset,
           q8b_pcie3a_rx_values[i].value);
        wr(phy + 0x800 + q8b_pcie3a_rx_values[i].offset,
           q8b_pcie3a_rx_values[i].value);
    }
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie3a_pcs_values); i++) {
        wr(phy + q8b_pcie3a_pcs_values[i].offset,
           q8b_pcie3a_pcs_values[i].value);
    }
    for (size_t i = 0; i < ARRAY_SIZE(q8b_pcie3a_pcs_misc_values); i++) {
        wr(phy + q8b_pcie3a_pcs_misc_values[i].offset,
           q8b_pcie3a_pcs_misc_values[i].value);
    }
    if (four_lane) {
        wr(phy + 0x0044, 0x1c);
    }
}

static int ecam_map_pcie2a(void) {
    if (!g_ecam2a_va &&
        map_window(PCIE2A_ECAM_PHYS, PCIE2A_ECAM_SIZE, 0, &g_ecam2a_va)) {
        return -1;
    }
    return 0;
}

static int configure_pcie2a_windows(void) {
    if (configure_outbound_atu_at(g_dbi2a_va, 0, PCIE2A_ECAM_PHYS,
                                  PCIE2A_CFG_TARGET, PCIE2A_ECAM_SIZE, 4) ||
        configure_outbound_atu_at(g_dbi2a_va, 2, PCIE2A_MEM32_BUS,
                                  PCIE2A_MEM32_PHYS, PCIE2A_MEM32_SIZE, 0)) {
        pcie_log("pcie: PCIe2A outbound ATU configuration failed\n");
        return -1;
    }
    return 0;
}

static int pcie2a_link_ready(void) {
    uint8_t cap = find_pcie_cap(g_dbi2a_va);
    if (!cap) {
        return -1;
    }
    return wait_bits(g_dbi2a_va + cap + 0x10, LINK_DLL_ACTIVE << 16,
                     LINK_DLL_ACTIVE << 16, PCIE_LINK_TIMEOUT_MS);
}

static int pcie2a_bringup(unsigned generation) {
    uintptr_t pcs;
    bool four_lane;

    if (map_pcie2a_registers()) {
        return -1;
    }
    if (g_pcie2a_up) {
        return 0;
    }

    /* UEFI normally leaves the NVMe slot trained and powered.  Keep that
     * live link whenever the firmware CFG0 aperture answers; a cold reset
     * here can drop an endpoint that is still servicing firmware state. */
    if (find_pcie_cap(g_dbi2a_va) && root_link_up_at(g_dbi2a_va)) {
        uint32_t id = 0xffffffffu;
        if (ecam_map_pcie2a() == 0) {
            id = rd(g_ecam2a_va);
        }
        if ((id & 0xffffu) == 0u || (id & 0xffffu) == 0xffffu) {
            if (configure_pcie2a_windows() == 0 && ecam_map_pcie2a() == 0) {
                id = rd(g_ecam2a_va);
            }
        }
        if ((id & 0xffffu) != 0u && (id & 0xffffu) != 0xffffu) {
            g_pcie2a_up = true;
            pcie_log("pcie: PCIe2A firmware handoff kept link up id=%08x\n",
                     id);
            return 0;
        }
    }

    pcie_log("pcie: PCIe2A NVMe power-on begin\n");
    pcie2a_configure_pins();
    pcie2a_perst(false);
    pcie2a_nvme_regulator(false);
    pcie_delay_us(10000);
    pcie2a_nvme_regulator(true);
    pcie_delay_us(5000);

    update(g_gcc_va + 0x52128, BIT(2), 0);
    if (wait_bits(g_gcc_va + 0x9d004, BIT(31), BIT(31), 100)) {
        goto fail;
    }
    update(g_gcc_va + 0x9d004, 0, BIT(11));
    if (rcg(0x9d064, 1) || rcg(0x9d044, 0x605)) {
        goto fail;
    }
    update(g_gcc_va + 0x52010, 0,
           BIT(10) | BIT(11) | BIT(12) | BIT(13) | BIT(14) | BIT(15));
    update(g_gcc_va + 0x52018, 0, BIT(12) | BIT(22));
    update(g_gcc_va + 0x8c034, 0, BIT(0));
    if (wait_bits(g_gcc_va + 0x9d024, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x9d028, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x9d014, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x9d030, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x9d038, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x9d040, BIT(31), 0, 100) ||
        wait_bits(g_gcc_va + 0x8c034, BIT(31), 0, 100)) {
        goto fail;
    }

    wr(g_gcc_va + 0x9d000, 1);
    wr(g_gcc_va + 0x9d13c, 1);
    wr(g_gcc_va + 0x9d144, 1);
    wr(g_gcc_va + 0x9d14c, 1);
    pcie_delay_us(1000);
    wr(g_gcc_va + 0x9d000, 0);
    wr(g_gcc_va + 0x9d13c, 0);
    wr(g_gcc_va + 0x9d144, 0);
    pcie_delay_us(1000);

    wr(g_parf2a_va + PARF_DEVICE_TYPE, 4);
    update(g_parf2a_va + PARF_PHY_CTRL, 1, 0);
    update(g_parf2a_va + PARF_SYS_CTRL, 0,
           BIT(13) | BIT(12) | BIT(10) | BIT(9) | BIT(6) | BIT(4) |
               BIT(2) | BIT(1));
    update(g_parf2a_va + PARF_MHI_RESET_CTRL, 0, BIT(4));
    update(g_parf2a_va + PARF_AXI_MSTR_WR_ADDR_HALT_V2, 0, BIT(31));
    wr(g_parf2a_va + PARF_Q2A_FLUSH, 0);

    four_lane = pcie2a_four_lane();
    pcs = g_phy2a_va + 0x200;
    update(pcs + 0x40, 0, BIT(0) | BIT(1));
    pcie2a_phy_port_init(g_phy2a_va, four_lane);
    if (four_lane) {
        pcie2a_phy_port_init(g_phy2a_va + PCIE2A_PORT_B_OFFSET, true);
    }
    update(g_gcc_va + 0x9d05c, BIT(0) | BIT(1), 0);
    update(g_gcc_va + 0x52010, 0, BIT(14));
    update(g_gcc_va + 0x52018, 0, BIT(22));
    wr(g_gcc_va + 0x9d14c, 0);
    update(pcs + 0x00, BIT(0), 0);
    update(pcs + 0x44, 0, BIT(0) | BIT(1));
    pcie_delay_us(1000);
    if (wait_bits(pcs + 0x14, BIT(6), 0, 10000)) {
        pcie_log("pcie: PCIe2A PHY ready timeout status=%08x\n",
                 rd(pcs + 0x14));
        goto fail;
    }

    if (!find_pcie_cap(g_dbi2a_va)) {
        pcie_log("pcie: PCIe2A DBI capability missing\n");
        goto fail;
    }
    configure_root_at(g_parf2a_va, g_dbi2a_va, PCIE2A_DBI_PHYS, generation,
                      1, four_lane ? 4 : 2);
    configure_equalization(g_dbi2a_va, generation);
    if (configure_pcie2a_windows()) {
        goto fail;
    }

    pcie_delay_us(100000);
    pcie2a_perst(true);
    pcie_delay_us(100000);
    update(g_parf2a_va + PARF_LTSSM, 0, LTSSM_ENABLE);
    pcie_log("pcie: PCIe2A LTSSM enabled on %u lanes\n",
             four_lane ? 4u : 2u);
    if (pcie2a_link_ready() != 0) {
        pcie_log("pcie: PCIe2A link timeout ltssm=%08x phy=%08x "
                 "gpio135/142/143/145=%08x/%08x/%08x/%08x\n",
                 rd(g_parf2a_va + PARF_LTSSM), rd(pcs + 0x14),
                 rd(gpio_reg(135) + 4), rd(gpio_reg(142)),
                 rd(gpio_reg(143) + 4), rd(gpio_reg(145) + 4));
        goto fail;
    }
    g_pcie2a_up = true;
    pcie_log("pcie: PCIe2A link up\n");
    return 0;

fail:
    g_pcie2a_up = false;
    pcie2a_perst(false);
    pcie_log("pcie: PCIe2A link training failed\n");
    return -4;
}

/* ---- ECAM / PCI configuration space / enumeration ----------------------- */

static int ecam_map(void) {
    if (g_ecam_va) {
        return 0;
    }
    if (map_window(PCIE4_ECAM_PHYS, PCIE4_ECAM_SIZE, 0, &g_ecam_va)) {
        return -1;
    }
    return 0;
}

#define PCIE_CTRL_PCIE2A 0u
#define PCIE_CTRL_PCIE4  3u

static inline uintptr_t cfg_addr_ctrl(unsigned controller, unsigned bus,
                                      unsigned device, unsigned function,
                                      unsigned reg) {
    if (controller == PCIE_CTRL_PCIE2A) {
        if (bus == 0) {
            return g_dbi2a_va + (reg & ~3u);
        }
        /* CFG0 target base already selects downstream bus 1. */
        return g_ecam2a_va + ((uintptr_t)device << 15) +
               ((uintptr_t)function << 12) + (reg & ~3u);
    }
    return g_ecam_va + ((uintptr_t)bus << 20) +
           ((uintptr_t)device << 15) + ((uintptr_t)function << 12) +
           (reg & ~3u);
}

static uint32_t cfg32_ctrl(unsigned controller, unsigned bus,
                           unsigned device, unsigned function,
                           unsigned reg) {
    return rd(cfg_addr_ctrl(controller, bus, device, function, reg));
}

static uint16_t cfg16_ctrl(unsigned controller, unsigned bus,
                           unsigned device, unsigned function,
                           unsigned reg) {
    uint32_t value = cfg32_ctrl(controller, bus, device, function, reg);
    return (uint16_t)(value >> ((reg & 2u) * 8u));
}

static void cfg_write16_ctrl(unsigned controller, unsigned bus,
                             unsigned device, unsigned function,
                             unsigned reg, uint16_t value) {
    uintptr_t addr =
        cfg_addr_ctrl(controller, bus, device, function, reg) + (reg & 2u);
    *(volatile uint16_t *)(uint64_t)addr = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void cfg_write32_ctrl(unsigned controller, unsigned bus,
                             unsigned device, unsigned function,
                             unsigned reg, uint32_t value) {
    wr(cfg_addr_ctrl(controller, bus, device, function, reg), value);
}

static inline uintptr_t cfg_addr(unsigned bus, unsigned device,
                                 unsigned function, unsigned reg) {
    return cfg_addr_ctrl(PCIE_CTRL_PCIE4, bus, device, function, reg);
}

static uint32_t cfg32(unsigned bus, unsigned device, unsigned function,
                      unsigned reg) {
    return cfg32_ctrl(PCIE_CTRL_PCIE4, bus, device, function, reg);
}

static uint16_t cfg16(unsigned bus, unsigned device, unsigned function,
                      unsigned reg) {
    return cfg16_ctrl(PCIE_CTRL_PCIE4, bus, device, function, reg);
}

static void cfg_write16(unsigned bus, unsigned device, unsigned function,
                        unsigned reg, uint16_t value) {
    cfg_write16_ctrl(PCIE_CTRL_PCIE4, bus, device, function, reg, value);
}

static void cfg_write32(unsigned bus, unsigned device, unsigned function,
                        unsigned reg, uint32_t value) {
    cfg_write32_ctrl(PCIE_CTRL_PCIE4, bus, device, function, reg, value);
}

static uint64_t bar_to_phys_ctrl(unsigned controller, uint64_t bar) {
    if (controller == PCIE_CTRL_PCIE2A) {
        if (bar >= PCIE2A_MEM32_BUS &&
            bar < PCIE2A_MEM32_BUS + PCIE2A_MEM32_SIZE) {
            return PCIE2A_MEM32_PHYS + (bar - PCIE2A_MEM32_BUS);
        }
        return 0;
    }
    if (bar >= PCIE4_MEM32_BUS && bar < PCIE4_MEM32_BUS + PCIE4_MEM32_SIZE) {
        return PCIE4_MEM32_PHY + (bar - PCIE4_MEM32_BUS);
    }
    if (bar >= PCIE4_MEM64_PHY &&
        bar < PCIE4_MEM64_PHY + PCIE4_MEM64_SIZE) {
        return bar;
    }
    return 0;
}

static uint64_t bar_to_phys(uint64_t bar) {
    return bar_to_phys_ctrl(PCIE_CTRL_PCIE4, bar);
}

static void fill_device_ctrl(unsigned controller, unsigned bus,
                             unsigned device, unsigned function,
                             sc8280xp_pcie_device_t *out, unsigned flags) {
    memset(out, 0, sizeof(*out));
    out->controller = (uint8_t)controller;
    uint32_t id =
        cfg32_ctrl(controller, bus, device, function, PCI_VENDOR_ID);
    uint32_t class_rev =
        cfg32_ctrl(controller, bus, device, function, PCI_CLASS_REVISION);
    uint32_t hdr =
        cfg32_ctrl(controller, bus, device, function, PCI_HEADER_TYPE);
    out->bus = (uint8_t)bus;
    out->device = (uint8_t)device;
    out->function = (uint8_t)function;
    out->vendor_id = (uint16_t)id;
    out->device_id = (uint16_t)(id >> 16);
    out->class_code = class_rev >> 8;
    out->revision = (uint8_t)class_rev;
    out->header_type = (uint8_t)(hdr >> 16);
    out->subsystem_vendor = cfg16_ctrl(controller, bus, device, function, 0x2c);
    out->subsystem_device = cfg16_ctrl(controller, bus, device, function, 0x2e);
    out->command = cfg16_ctrl(controller, bus, device, function, PCI_COMMAND);
    if (flags & SC8280XP_PCIE_ENABLE_MEMORY) {
        out->command |= PCI_COMMAND_MEMORY;
    }
    if (flags & SC8280XP_PCIE_ENABLE_MASTER) {
        out->command |= PCI_COMMAND_MASTER;
    }
    if (out->command !=
        cfg16_ctrl(controller, bus, device, function, PCI_COMMAND)) {
        cfg_write16_ctrl(controller, bus, device, function, PCI_COMMAND,
                         out->command);
    }
    unsigned bars = (out->header_type & 0x7fu) == 1 ? 2 : 6;
    for (unsigned i = 0; i < bars; i++) {
        unsigned bar_index = i;
        uint32_t low =
            cfg32_ctrl(controller, bus, device, function, PCI_BAR0 + 4 * i);
        if (!low || low == 0xffffffffu) {
            continue;
        }
        uint64_t bar = low & ~0xfULL;
        if ((low & 7u) == 4 && i + 1 < bars) {
            bar |= (uint64_t)cfg32_ctrl(controller, bus, device, function,
                                        PCI_BAR0 + 4 * (i + 1))
                   << 32;
            i++;
        }
        out->bar[bar_index] = bar;
        out->bar_phys[bar_index] = bar_to_phys_ctrl(controller, bar);
    }
    uintptr_t cfg = cfg_addr_ctrl(controller, bus, device, function, 0);
    uint8_t cap = find_pcie_cap(cfg);
    out->pcie_cap = cap;
    out->vpd_cap = find_cap(cfg, PCI_CAP_ID_VPD);
    if (out->vendor_id == SC8280XP_PCIE_WLAN_VENDOR_ID &&
        out->device_id == SC8280XP_PCIE_WLAN_DEVICE_ID) {
        uint16_t serial_cap = find_ext_serial_cap(cfg);
        if (serial_cap) {
            uint32_t lo =
                cfg32_ctrl(controller, bus, device, function, serial_cap + 4);
            uint32_t hi =
                cfg32_ctrl(controller, bus, device, function, serial_cap + 8);
            out->serial_number = lo | ((uint64_t)hi << 32);
            out->serial_valid = out->serial_number != 0 &&
                                out->serial_number != UINT64_MAX;
        }
    }
    if (cap) {
        uint32_t link =
            cfg32_ctrl(controller, bus, device, function, cap + 0x10) >> 16;
        out->link_speed = (uint8_t)(link & 0xfu);
        out->link_width = (uint8_t)((link >> 4) & 0x3fu);
    }
}

static void fill_device(unsigned bus, unsigned device, unsigned function,
                        sc8280xp_pcie_device_t *out, unsigned flags) {
    fill_device_ctrl(PCIE_CTRL_PCIE4, bus, device, function, out, flags);
}

static int size_function_bars(unsigned controller,
                              sc8280xp_pcie_device_t *d,
                              uint32_t attr[6]) {
    unsigned bars = (d->header_type & 0x7f) == 1 ? 2 : 6;
    uint64_t mem32_size =
        controller == PCIE_CTRL_PCIE2A ? PCIE2A_MEM32_SIZE : PCIE4_MEM32_SIZE;
    memset(d->bar, 0, sizeof(d->bar));
    memset(d->bar_phys, 0, sizeof(d->bar_phys));
    memset(d->bar_size, 0, sizeof(d->bar_size));
    for (unsigned i = 0; i < bars; i++) {
        unsigned reg = PCI_BAR0 + i * 4;
        uint32_t low = cfg32_ctrl(controller, d->bus, d->device, d->function,
                                  reg);
        bool wide = !(low & 1) && (low & 6) == 4;
        uint32_t high = 0, mask_high = 0;
        if (wide && i + 1 >= bars) {
            return -1;
        }
        if (wide) {
            high = cfg32_ctrl(controller, d->bus, d->device, d->function,
                              reg + 4);
        }
        cfg_write32_ctrl(controller, d->bus, d->device, d->function, reg,
                         0xffffffffu);
        if (wide) {
            cfg_write32_ctrl(controller, d->bus, d->device, d->function,
                             reg + 4, 0xffffffffu);
        }
        uint32_t mask =
            cfg32_ctrl(controller, d->bus, d->device, d->function, reg);
        if (wide) {
            mask_high = cfg32_ctrl(controller, d->bus, d->device, d->function,
                                   reg + 4);
        }
        cfg_write32_ctrl(controller, d->bus, d->device, d->function, reg, low);
        if (wide) {
            cfg_write32_ctrl(controller, d->bus, d->device, d->function,
                             reg + 4, high);
        }
        if (low & 1) {
            continue;
        }
        uint64_t size;
        if (wide) {
            uint64_t bits = ((uint64_t)mask_high << 32) | (mask & ~0xfu);
            size = bits ? ~bits + 1 : 0;
        } else {
            uint32_t bits = mask & ~0xfu;
            size = bits ? (uint32_t)(~bits + 1) : 0;
        }
        if (size) {
            if ((low & 6) != 0 && !wide) {
                return -1;
            }
            if (size > mem32_size || (size & (size - 1))) {
                return -1;
            }
            d->bar_size[i] = (uint32_t)size;
            attr[i] = low & 0xf;
            pcie_log("pcie: BAR%u size=%x flags=%x\n", i, d->bar_size[i],
                     attr[i]);
        }
        if (wide) {
            i++;
        }
    }
    return 0;
}

static int assign_host_resources(unsigned controller, uintptr_t dbi,
                                 sc8280xp_pcie_device_t *d,
                                 unsigned flags) {
    uint32_t attr[6] = {0};
    uint64_t mem32_bus =
        controller == PCIE_CTRL_PCIE2A ? PCIE2A_MEM32_BUS : PCIE4_MEM32_BUS;
    uint64_t mem32_size =
        controller == PCIE_CTRL_PCIE2A ? PCIE2A_MEM32_SIZE : PCIE4_MEM32_SIZE;
    uint64_t next = mem32_bus;
    d->command &= ~7u;
    cfg_write16_ctrl(controller, d->bus, d->device, d->function, PCI_COMMAND,
                     d->command);
    if (size_function_bars(controller, d, attr)) {
        return -1;
    }
    for (unsigned bar = 0; bar < 6; bar++) {
        uint64_t size = d->bar_size[bar];
        if (!size) {
            continue;
        }
        uint64_t align = size;
        uint64_t addr = (next + align - 1) & ~(align - 1);
        if (addr + size > mem32_bus + mem32_size) {
            return -1;
        }
        d->bar[bar] = addr;
        d->bar_phys[bar] = bar_to_phys_ctrl(controller, addr);
        next = addr + size;
    }
    for (unsigned bar = 0; bar < 6; bar++) {
        if (!d->bar_size[bar]) {
            continue;
        }
        if (!d->bar[bar]) {
            return -1;
        }
        unsigned reg = PCI_BAR0 + bar * 4;
        uint32_t value = (uint32_t)d->bar[bar] | attr[bar];
        cfg_write32_ctrl(controller, d->bus, d->device, d->function, reg,
                         value);
        if ((attr[bar] & 6) == 4) {
            cfg_write32_ctrl(controller, d->bus, d->device, d->function,
                             reg + 4, 0);
            if (cfg32_ctrl(controller, d->bus, d->device, d->function,
                           reg + 4)) {
                return -1;
            }
        }
        if (cfg32_ctrl(controller, d->bus, d->device, d->function, reg) !=
            value) {
            return -1;
        }
        pcie_log("pcie: BAR%u=%08x cpu=%llx\n", bar, value,
                 (unsigned long long)d->bar_phys[bar]);
    }
    /* Root port memory window covers the assigned 32-bit aperture. */
    uint32_t base_field = (uint32_t)((mem32_bus >> 16) & 0xfff0u);
    wr(dbi + 0x20,
       next > mem32_bus
           ? (((uint32_t)(next - 1) & 0xfff00000u) | base_field)
           : 0x0000fff0u);
    wr(dbi + 0x24, 0x0000fff0u);
    wr(dbi + 0x28, 0);
    wr(dbi + 0x2c, 0);
    *(volatile uint16_t *)(uint64_t)(dbi + PCI_COMMAND) =
        (uint16_t)((rd(dbi + PCI_COMMAND) & ~7u) |
                   PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);
    __asm__ volatile("dsb sy" ::: "memory");
    if (flags & SC8280XP_PCIE_ENABLE_MEMORY) {
        d->command |= PCI_COMMAND_MEMORY;
    }
    if (flags & SC8280XP_PCIE_ENABLE_MASTER) {
        d->command |= PCI_COMMAND_MASTER;
    }
    cfg_write16_ctrl(controller, d->bus, d->device, d->function, PCI_COMMAND,
                     d->command);
    d->command =
        cfg16_ctrl(controller, d->bus, d->device, d->function, PCI_COMMAND);
    return 0;
}

static void configure_endpoint_pcie(unsigned controller, unsigned bus,
                                    unsigned device, unsigned function,
                                    uint8_t pcie_cap) {
    if (!pcie_cap) {
        return;
    }
    uintptr_t cfg = cfg_addr_ctrl(controller, bus, device, function, 0);
    uint16_t devctl = rd16(cfg + pcie_cap + 0x08u);
    uint16_t new_devctl =
        (uint16_t)((devctl & ~PCIE_DEVCTL_128_512_MASK) |
                   PCIE_DEVCTL_MPS_128_MRRS_512);
    wr16(cfg + pcie_cap + 0x08u, new_devctl);
    uint16_t linkctl = rd16(cfg + pcie_cap + 0x10u);
    uint16_t new_linkctl = (uint16_t)(linkctl & ~3u);
    wr16(cfg + pcie_cap + 0x10u, new_linkctl);
    pcie_log("pcie: ep devctl=%x->%x/%x linkctl=%x->%x/%x linksta=%x\n",
            devctl, new_devctl, rd16(cfg + pcie_cap + 0x08u),
            linkctl, new_linkctl, rd16(cfg + pcie_cap + 0x10u),
            rd16(cfg + pcie_cap + 0x12u));
}

static void configure_endpoint_ext(unsigned controller, unsigned bus,
                                   unsigned device, unsigned function) {
    uintptr_t cfg = cfg_addr_ctrl(controller, bus, device, function, 0);
    uint16_t l1ss = find_ext_cap_cfg(cfg, PCIE_EXT_CAP_ID_L1SS);
    if (l1ss) {
        uint32_t c1 =
            cfg32_ctrl(controller, bus, device, function, l1ss + 0x08u);
        cfg_write32_ctrl(controller, bus, device, function, l1ss + 0x08u,
                         c1 & ~0x0fu);
        pcie_log("pcie: ep l1ss cap=%x ctl1=%x->%x\n", l1ss, c1,
                cfg32_ctrl(controller, bus, device, function, l1ss + 0x08u));
    }
    uint16_t aer = find_ext_cap_cfg(cfg, PCIE_EXT_CAP_ID_AER);
    if (aer) {
        uint32_t st =
            cfg32_ctrl(controller, bus, device, function, aer + 0x04u);
        pcie_log("pcie: ep aer cap=%x uncor=%08x cor=%08x\n", aer, st,
                cfg32_ctrl(controller, bus, device, function, aer + 0x10u));
        cfg_write32_ctrl(controller, bus, device, function, aer + 0x04u, st);
        cfg_write32_ctrl(controller, bus, device, function, aer + 0x08u,
                         0xffffffffu);
        cfg_write32_ctrl(controller, bus, device, function, aer + 0x10u,
                    cfg32_ctrl(controller, bus, device, function, aer + 0x10u));
        cfg_write32_ctrl(controller, bus, device, function, aer + 0x14u,
                         0xffffffffu);
    }
}

static void put_endpoint_d0(unsigned controller, unsigned bus,
                            unsigned device, unsigned function) {
    uintptr_t ecfg = cfg_addr_ctrl(controller, bus, device, function, 0);
    uint8_t pm = find_cap(ecfg, PCI_CAP_ID_PM);
    if (pm) {
        uint16_t pmcsr =
            cfg16_ctrl(controller, bus, device, function, pm + 4u);
        if (pmcsr & 3u) {
            cfg_write16_ctrl(controller, bus, device, function, pm + 4u,
                             (uint16_t)(pmcsr & ~3u));
        }
        pcie_log("pcie: ep pm cap=%x csr=%x->%x\n", pm, pmcsr,
                cfg16_ctrl(controller, bus, device, function, pm + 4u));
    } else {
        pcie_log("pcie: ep pm capability missing\n");
    }
}

int sc8280xp_pcie_probe_wlan(sc8280xp_pcie_device_t *out) {
    if (!out) {
        return -1;
    }
    if (map_controller_registers()) {
        return -1;
    }
    if (sc8280xp_pcie_power_on(2) != 0) {
        return -1;
    }
    if (!g_pcie4_wifi_powered || !g_pcie4_up) {
        return -1;
    }
    if (ecam_map()) {
        return -1;
    }
    if (!root_link_up()) {
        pcie_log("pcie: root link not active\n");
        return -1;
    }
    uint32_t id = cfg32(1, 0, 0, PCI_VENDOR_ID);
    if ((id & 0xffffu) != SC8280XP_PCIE_WLAN_VENDOR_ID ||
        (id >> 16) != SC8280XP_PCIE_WLAN_DEVICE_ID) {
        pcie_log("pcie: endpoint not found bus1 dev0 id=%08x\n", id);
        return -1;
    }
    /* Linux PCI core transitions the endpoint to D0 before probing. */
    put_endpoint_d0(PCIE_CTRL_PCIE4, 1, 0, 0);
    unsigned flags = SC8280XP_PCIE_ENABLE_MEMORY |
                     SC8280XP_PCIE_ENABLE_MASTER |
                     SC8280XP_PCIE_DISABLE_ASPM |
                     SC8280XP_PCIE_ASSIGN_RESOURCES;
    sc8280xp_pcie_device_t d;
    fill_device(1, 0, 0, &d, flags & ~(SC8280XP_PCIE_ENABLE_MEMORY |
                                       SC8280XP_PCIE_ENABLE_MASTER));
    if (assign_host_resources(PCIE_CTRL_PCIE4, g_dbi_va, &d, flags)) {
        pcie_log("pcie: resource assignment failed\n");
        return -1;
    }
    /* Match Linux: MPS=128, MRRS=512, error reporting on, no-snoop off,
     * and disable ASPM L0s/L1 + L1SS while firmware is downloaded. */
    if (!d.pcie_cap) {
        d.pcie_cap = (uint8_t)find_pcie_cap(cfg_addr(1, 0, 0, 0));
    }
    configure_endpoint_pcie(PCIE_CTRL_PCIE4, d.bus, d.device, d.function,
                            d.pcie_cap);
    configure_endpoint_ext(PCIE_CTRL_PCIE4, d.bus, d.device, d.function);
    if (d.pcie_cap) {
        uint32_t link = cfg32(d.bus, d.device, d.function,
                              d.pcie_cap + 0x10u) >> 16;
        d.link_speed = (uint8_t)(link & 0xfu);
        d.link_width = (uint8_t)((link >> 4) & 0x3fu);
    }
    pcie_log("pcie: %02x:%02x.%u %04x:%04x sub=%04x:%04x BAR0=%llx cmd=%04x link=%u/%u\n",
            d.bus, d.device, d.function, d.vendor_id, d.device_id,
            d.subsystem_vendor, d.subsystem_device,
            (unsigned long long)d.bar_phys[0], d.command,
            d.link_speed, d.link_width);
    g_wlan_device = d;
    g_device_ready = true;
    *out = d;
    return 0;
}

int sc8280xp_pcie_wlan_probe(sc8280xp_pcie_device_t *out) {
    if (!out) {
        return -1;
    }
    if (g_device_ready) {
        *out = g_wlan_device;
        return 0;
    }
    return sc8280xp_pcie_probe_wlan(out);
}

int sc8280xp_pcie_nvme_probe(sc8280xp_pcie_device_t *out) {
    if (!out) {
        return -1;
    }
    if (g_nvme_device_ready) {
        *out = g_nvme_device;
        return 0;
    }
    if (pcie2a_bringup(3) != 0) {
        return -1;
    }
    if (ecam_map_pcie2a() != 0) {
        return -1;
    }
    if (!root_link_up_at(g_dbi2a_va)) {
        pcie_log("pcie: PCIe2A root link not active\n");
        return -1;
    }
    uint32_t id =
        cfg32_ctrl(PCIE_CTRL_PCIE2A, 1, 0, 0, PCI_VENDOR_ID);
    uint32_t class_rev =
        cfg32_ctrl(PCIE_CTRL_PCIE2A, 1, 0, 0, PCI_CLASS_REVISION);
    if ((id & 0xffffu) == 0u || (id & 0xffffu) == 0xffffu ||
        ((class_rev >> 8) & 0xffffffu) != 0x010802u) {
        pcie_log("pcie: PCIe2A endpoint is not NVMe id=%08x class=%06x\n",
                 id, class_rev >> 8);
        return -1;
    }
    put_endpoint_d0(PCIE_CTRL_PCIE2A, 1, 0, 0);
    unsigned flags = SC8280XP_PCIE_ENABLE_MEMORY |
                     SC8280XP_PCIE_ENABLE_MASTER |
                     SC8280XP_PCIE_DISABLE_ASPM |
                     SC8280XP_PCIE_ASSIGN_RESOURCES;
    sc8280xp_pcie_device_t d;
    fill_device_ctrl(PCIE_CTRL_PCIE2A, 1, 0, 0, &d,
                     flags & ~(SC8280XP_PCIE_ENABLE_MEMORY |
                               SC8280XP_PCIE_ENABLE_MASTER));
    if (assign_host_resources(PCIE_CTRL_PCIE2A, g_dbi2a_va, &d, flags)) {
        pcie_log("pcie: PCIe2A resource assignment failed\n");
        return -1;
    }
    if (!d.pcie_cap) {
        d.pcie_cap =
            (uint8_t)find_pcie_cap(cfg_addr_ctrl(PCIE_CTRL_PCIE2A, 1, 0, 0, 0));
    }
    configure_endpoint_pcie(PCIE_CTRL_PCIE2A, d.bus, d.device, d.function,
                            d.pcie_cap);
    configure_endpoint_ext(PCIE_CTRL_PCIE2A, d.bus, d.device, d.function);
    if (d.pcie_cap) {
        uint32_t link =
            cfg32_ctrl(PCIE_CTRL_PCIE2A, d.bus, d.device, d.function,
                       d.pcie_cap + 0x10u) >> 16;
        d.link_speed = (uint8_t)(link & 0xfu);
        d.link_width = (uint8_t)((link >> 4) & 0x3fu);
    }
    pcie_log("pcie: NVMe %02x:%02x.%u %04x:%04x class=%06x "
             "BAR0=%llx size=%x cmd=%04x link=%u/%u\n",
             d.bus, d.device, d.function, d.vendor_id, d.device_id,
             d.class_code, (unsigned long long)d.bar_phys[0],
             d.bar_size[0], d.command, d.link_speed, d.link_width);
    g_nvme_device = d;
    g_nvme_device_ready = true;
    *out = d;
    return 0;
}

int sc8280xp_pcie_map_bar(const sc8280xp_pcie_device_t *device, unsigned bar,
                          uint32_t size, uintptr_t *out_va) {
    if (!device || !out_va || bar >= 6 || !size ||
        !device->bar_phys[bar] || (size & 0xfffu) ||
        (device->bar_phys[bar] & 0xfffu)) {
        return -1;
    }
    if (device->bar_size[bar] && size > device->bar_size[bar]) {
        pcie_log("pcie: BAR%u map size=%x exceeds bar_size=%x\n", bar, size,
                device->bar_size[bar]);
        return -1;
    }
    return map_window(device->bar_phys[bar], size, 0, out_va);
}

static int prepare_wlan_dma_on(const sc8280xp_pcie_device_t *d,
                               uint64_t sink) {
    if (!d || !sink || !g_pcie4_up || !root_link_up()) {
        return -1;
    }
    if (cfg32(1, 0, 0, 0) != 0x110317cb) {
        return -1;
    }
    /* Match the working Gaokun3 stack: only restore MSI and PCI command
     * after SOC reset; no extra AER/L1SS/MPS config accesses are needed. */
    unsigned cap = cfg32(1, 0, 0, PCI_CAP_PTR) & 0xfc;
    for (unsigned i = 0; i < 48 && cap >= 0x40; i++) {
        uint32_t v = cfg32(1, 0, 0, cap);
        if ((v & 0xff) == PCI_CAP_ID_MSI) {
            uint16_t ctl = (uint16_t)(v >> 16);
            bool wide = (ctl & BIT(7)) != 0;
            if (!wide && (sink >> 32)) {
                pcie_log("pcie: WLAN MSI sink %llx above 32-bit window\n",
                        (unsigned long long)sink);
                return -1;
            }
            cfg_write16(1, 0, 0, cap + 2, (uint16_t)(ctl & ~1u));
            cfg_write32(1, 0, 0, cap + 4, (uint32_t)sink);
            if (wide) {
                cfg_write32(1, 0, 0, cap + 8, (uint32_t)(sink >> 32));
            }
            cfg_write16(1, 0, 0, cap + (wide ? 12 : 8), 0x5743);
            cfg_write16(1, 0, 0, cap + 2,
                        (uint16_t)((ctl & ~(7u << 4)) | 1u));
            uint16_t command = cfg16(1, 0, 0, PCI_COMMAND);
            cfg_write16(1, 0, 0, PCI_COMMAND,
                        (uint16_t)(command | PCI_COMMAND_MEMORY |
                                   PCI_COMMAND_MASTER));
            pcie_log("pcie: WLAN DMA restored cmd=%04x msi=%04x sink=%llx\n",
                    cfg16(1, 0, 0, PCI_COMMAND),
                    cfg16(1, 0, 0, cap + 2),
                    (unsigned long long)sink);
            return (cfg16(1, 0, 0, PCI_COMMAND) & 6) == 6 &&
                           (cfg16(1, 0, 0, cap + 2) & 1)
                       ? 0
                       : -1;
        }
        cap = (v >> 8) & 0xfc;
    }
    return -1;
}

int sc8280xp_pcie_prepare_wlan_dma(void) {
    if (!g_device_ready) {
        pcie_log("pcie: prepare_wlan_dma not ready\n");
        return -1;
    }
    if (!g_wlan_msi_sink) {
        long va = mk_dma_alloc(WLAN_MSI_SINK_BYTES, 0x4000);
        if (va <= 0) {
            pcie_log("pcie: MSI sink DMA allocation failed %ld\n", va);
            return -1;
        }
        long pa = mk_phys((const void *)(uintptr_t)va);
        if (pa <= 0) {
            pcie_log("pcie: MSI sink phys failed %ld\n", pa);
            return -1;
        }
        g_wlan_msi_sink = (uint64_t)pa;
    }
    return prepare_wlan_dma_on(&g_wlan_device, g_wlan_msi_sink);
}

/* ---- pcie.v1 standard interface ----------------------------------------- */

static int pcie_config_ready(void) {
    return g_initialized && g_ecam_va && pcie_link_up();
}

static int pcie_cfg_valid(unsigned int bus, unsigned int devfn,
                          unsigned int where, unsigned int align) {
    if (bus >= (PCIE4_ECAM_SIZE >> 20) || devfn > 0xffu ||
        where >= 0x1000u || (where & (align - 1u)) != 0) {
        return 0;
    }
    return 1;
}

int pcie_init_with_base(unsigned long base) {
    if (base && base != PCIE4_PARF_PHYS) {
        return -22;
    }
    if (map_controller_registers()) {
        return -1;
    }
    g_initialized = 0;
    if (sc8280xp_pcie_power_on(2) || !g_pcie4_up || !root_link_up()) {
        return -1;
    }
    if (ecam_map()) {
        return -1;
    }
    g_initialized = 1;
    return 0;
}

int pcie_init(void) {
    return pcie_init_with_base(0);
}

int pcie_link_up(void) {
    if (!g_maps_ready || !g_dbi_va || !g_pcie4_up) {
        return 0;
    }
    return root_link_up_at(g_dbi_va) ? 1 : 0;
}

unsigned int pcie_status(void) {
    if (!g_maps_ready || !g_parf_va) {
        return 0;
    }
    return rd(g_parf_va + PARF_LTSSM);
}

unsigned int pcie_config_read32(unsigned int bus, unsigned int devfn,
                                unsigned int where) {
    if (!pcie_cfg_valid(bus, devfn, where, 4u) || !pcie_config_ready()) {
        return 0xffffffffu;
    }
    return cfg32(bus, devfn >> 3, devfn & 7u, where);
}

int pcie_config_write32(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned int value) {
    if (!pcie_cfg_valid(bus, devfn, where, 4u)) {
        return -22;
    }
    if (!pcie_config_ready()) {
        return -1;
    }
    cfg_write32(bus, devfn >> 3, devfn & 7u, where, value);
    return 0;
}

unsigned int pcie_config_read16(unsigned int bus, unsigned int devfn,
                                unsigned int where) {
    if (!pcie_cfg_valid(bus, devfn, where, 2u) || !pcie_config_ready()) {
        return 0xffffu;
    }
    return cfg16(bus, devfn >> 3, devfn & 7u, where);
}

int pcie_config_write16(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned short value) {
    if (!pcie_cfg_valid(bus, devfn, where, 2u)) {
        return -22;
    }
    if (!pcie_config_ready()) {
        return -1;
    }
    cfg_write16(bus, devfn >> 3, devfn & 7u, where, value);
    return 0;
}

unsigned int pcie_config_read8(unsigned int bus, unsigned int devfn,
                               unsigned int where) {
    if (!pcie_cfg_valid(bus, devfn, where, 1u) || !pcie_config_ready()) {
        return 0xffu;
    }
    unsigned int word =
        pcie_config_read32(bus, devfn, where & ~3u);
    return (word >> ((where & 3u) * 8u)) & 0xffu;
}

int pcie_config_write8(unsigned int bus, unsigned int devfn,
                       unsigned int where, unsigned char value) {
    if (!pcie_cfg_valid(bus, devfn, where, 1u)) {
        return -22;
    }
    if (!pcie_config_ready()) {
        return -1;
    }
    uintptr_t addr =
        cfg_addr(bus, devfn >> 3, devfn & 7u, where) + (where & 3u);
    *(volatile uint8_t *)(uint64_t)addr = value;
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

int pcie_enable_bus(unsigned int secondary_bus) {
    if (secondary_bus == 0 || secondary_bus > 0xffu) {
        return -22;
    }
    if (!g_maps_ready || !g_initialized || !g_dbi_va) {
        return -1;
    }
    *(volatile uint8_t *)(uint64_t)(g_dbi_va + PCI_PRIMARY_BUS) = 0;
    *(volatile uint8_t *)(uint64_t)(g_dbi_va + PCI_PRIMARY_BUS + 1u) =
        (uint8_t)secondary_bus;
    *(volatile uint8_t *)(uint64_t)(g_dbi_va + PCI_PRIMARY_BUS + 2u) =
        (uint8_t)secondary_bus;
    /* Expose the 32-bit non-prefetchable aperture 0x40000000..0x4fffffff. */
    wr(g_dbi_va + 0x20, 0x4fff4000u);
    wr(g_dbi_va + 0x24, 0x0000fff0u);
    wr(g_dbi_va + 0x28, 0);
    wr(g_dbi_va + 0x2c, 0);
    uint16_t command = (uint16_t)rd(g_dbi_va + PCI_COMMAND);
    *(volatile uint16_t *)(uint64_t)(g_dbi_va + PCI_COMMAND) =
        (uint16_t)(command | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

int pcie_find_capability(unsigned int bus, unsigned int devfn,
                         unsigned int cap_id) {
    if (cap_id == 0 || cap_id > 0xffu) {
        return -1;
    }
    unsigned int status = pcie_config_read16(bus, devfn, 0x06u);
    if (status == 0xffffu || !(status & 0x0010u)) {
        return -1;
    }
    unsigned int ptr = pcie_config_read8(bus, devfn, PCI_CAP_PTR) & 0xfcu;
    if (ptr < 0x40u) {
        return -1;
    }
    unsigned char seen[32];
    memset(seen, 0, sizeof(seen));
    for (unsigned int i = 0; i < 64u; i++) {
        if (ptr < 0x40u || ptr > 0xfcu || (ptr & 3u)) {
            return -1;
        }
        if (seen[ptr >> 3] & (1u << (ptr & 7u))) {
            return -1;
        }
        seen[ptr >> 3] |= (unsigned char)(1u << (ptr & 7u));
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

int pcie_bar_assign(unsigned int bus, unsigned int devfn, unsigned int bar,
                    unsigned long long addr) {
    if (bar > 5u || (addr & 0xfull) != 0) {
        return -22;
    }
    unsigned int where = PCI_BAR0 + bar * 4u;
    unsigned int low = pcie_config_read32(bus, devfn, where);
    if (low == 0xffffffffu) {
        return -1;
    }
    if (low & 1u) {
        return -22;
    }
    unsigned int type = low & 6u;
    unsigned int flags = low & 0xfu;
    if (type == 0) {
        if (addr > 0xfffffff0ULL) {
            return -22;
        }
        return pcie_config_write32(
            bus, devfn, where,
            ((unsigned int)addr & 0xfffffff0u) | flags);
    }
    if (type == 4u) {
        if (bar >= 5u) {
            return -22;
        }
        int rc = pcie_config_write32(
            bus, devfn, where,
            ((unsigned int)addr & 0xfffffff0u) | flags);
        if (rc != 0) {
            return rc;
        }
        return pcie_config_write32(bus, devfn, where + 4u,
                                   (unsigned int)(addr >> 32));
    }
    return -22;
}

int pcie_set_inbound_window(unsigned int win, unsigned long long pci_base,
                            unsigned long long cpu_base,
                            unsigned long long size) {
    if (win < 1u || win > 4u) {
        return -22;
    }
    if (size == 0) {
        if (!g_maps_ready || !g_dbi_va) {
            return 0;
        }
        uintptr_t atu =
            g_dbi_va + DBI_ATU_BASE + (win - 1u) * 0x200u + 0x100u;
        wr(atu + 0x04, 0);
        wr(atu + 0x00, 0);
        wr(atu + 0x08, 0);
        wr(atu + 0x0c, 0);
        wr(atu + 0x10, 0);
        wr(atu + 0x14, 0);
        wr(atu + 0x18, 0);
        wr(atu + 0x20, 0);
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
    if (map_controller_registers()) {
        return -1;
    }
    uintptr_t atu =
        g_dbi_va + DBI_ATU_BASE + (win - 1u) * 0x200u + 0x100u;
    uint64_t limit = pci_base + size - 1ULL;
    wr(atu + 0x08, (uint32_t)pci_base);
    wr(atu + 0x0c, (uint32_t)(pci_base >> 32));
    wr(atu + 0x10, (uint32_t)limit);
    wr(atu + 0x14, (uint32_t)cpu_base);
    wr(atu + 0x18, (uint32_t)(cpu_base >> 32));
    wr(atu + 0x20, (uint32_t)(limit >> 32));
    uint32_t ctrl1 = (limit >> 32) > (pci_base >> 32) ? BIT(13) : 0;
    wr(atu + 0x00, ctrl1);
    wr(atu + 0x04, BIT(31));
    return wait_bits(atu + 0x04, BIT(31), BIT(31), 100) ? -1 : 0;
}

int pcie_set_outbound_window(unsigned int win, unsigned long cpu_base,
                             unsigned long pci_base, unsigned long size) {
    if (win >= 4u || size == 0) {
        return -22;
    }
    if ((cpu_base & 0xfffffUL) != 0) {
        return -22;
    }
    if (size - 1UL > ~0UL - cpu_base) {
        return -22;
    }
    if (map_controller_registers()) {
        return -1;
    }
    return configure_outbound_atu(win, cpu_base, pci_base, size, 0) ? -1 : 0;
}
