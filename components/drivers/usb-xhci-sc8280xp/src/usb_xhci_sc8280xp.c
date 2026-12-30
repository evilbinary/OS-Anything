/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP DWC3 xHCI + USB core + hub + HID + BOT/SCSI storage.
 *
 * Adapted from YiYiYa duck/modules/usb (sc8280xp.c, usb.c, hub.c, hid.c,
 * usb_keyboard.c, usb_mouse.c).  The EL0 build maps the xHCI MMIO pages with
 * rt_map_device() and allocates one physically contiguous non-cacheable DMA
 * pool with rt_dma_alloc(); no kernel allocator/device registry is used.
 */

#include "usb_xhci_sc8280xp.h"

#include "runtime.h"
#include "libuser.h"

#include <stdarg.h>
#include <stdio.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char i8;
typedef short i16;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;

/* ---- small runtime helpers ----------------------------------------------- */

#define USB_XHCI_HEAP_BYTES (64UL * 1024UL)
static unsigned char g_heap[USB_XHCI_HEAP_BYTES] __attribute__((aligned(16)));
static unsigned long g_heap_used;

static void *usb_xhci_memset(void *dst, int c, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    while (n--) {
        *d++ = (unsigned char)c;
    }
    return dst;
}

static void *usb_xhci_memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

static void *usb_xhci_alloc(unsigned long size) {
    if (size == 0) {
        return 0;
    }
    unsigned long aligned = (g_heap_used + 15UL) & ~15UL;
    if (aligned + size > USB_XHCI_HEAP_BYTES) {
        return 0;
    }
    void *p = &g_heap[aligned];
    g_heap_used = aligned + size;
    usb_xhci_memset(p, 0, size);
    return p;
}

static int g_log_async;

void usb_xhci_set_log_async(int on) {
    g_log_async = on ? 1 : 0;
}

static void usb_xhci_log(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if ((unsigned long)n >= sizeof(buf)) {
        n = (int)sizeof(buf) - 1;
    }
    if (g_log_async) {
        (void)oa_write(1, buf, (unsigned long)n);
    } else {
        (void)oa_write_sync(1, buf, (unsigned long)n);
    }
}

/* oa_clock_ms() uses the direct monotonic-time syscall, not an IPC
 * round-trip to the single-threaded clock service. */
static u32 sc_now_ms(void) {
    long ms = oa_clock_ms();
    return ms > 0 ? (u32)ms : 0;
}

static int sc_elapsed_ms(u32 t0, u32 limit_ms) {
    if (t0 == 0) {
        return 0;
    }
    u32 now = sc_now_ms();
    if (now < t0) {
        return 0;
    }
    return (now - t0) >= limit_ms;
}

static void sc_delay_us(u32 us) {
    if (us == 0) {
        return;
    }
    if (us >= 1000) {
        unsigned long ticks = (us + 999u) / 1000u;
        if (ticks == 0) {
            ticks = 1;
        }
        rt_sleep_ticks(ticks);
        return;
    }
    volatile u32 n = us * 100u;
    while (n--) {
        __asm__ volatile("nop");
    }
}

static inline void barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

/* ---- DMA pool ------------------------------------------------------------ */

#define SC_DMA_SIZE 0x100000u
#define SC_DMA_ALIGN 0x10000u

static u8 *g_dma_base;
static u64 g_dma_phys;
static u32 g_dma_used;
static int g_dma_ready;

static int dma_init(void) {
    if (g_dma_ready) {
        return 0;
    }
    long va = rt_dma_alloc(SC_DMA_SIZE, SC_DMA_ALIGN);
    if (va <= 0) {
        usb_xhci_log("[usb] dma alloc failed (%ld)\n", va);
        return -1;
    }
    long pa = rt_phys((const void *)va);
    if (pa <= 0) {
        usb_xhci_log("[usb] dma phys failed (%ld)\n", pa);
        return -1;
    }
    g_dma_base = (u8 *)(unsigned long)va;
    g_dma_phys = (u64)(unsigned long)pa;
    g_dma_used = 0;
    usb_xhci_memset(g_dma_base, 0, SC_DMA_SIZE);
    g_dma_ready = 1;
    return 0;
}

static void *dma_alloc(u32 size, u32 align, u64 *bus) {
    if (!g_dma_ready || align == 0) {
        return 0;
    }
    u32 off = (g_dma_used + align - 1u) & ~(align - 1u);
    if (off + size > SC_DMA_SIZE) {
        return 0;
    }
    g_dma_used = off + size;
    if (bus) {
        *bus = g_dma_phys + (u64)off;
    }
    return g_dma_base + off;
}

static u64 dma_phys_ptr(const void *p) {
    return g_dma_phys + (u64)((const u8 *)p - g_dma_base);
}

static void dma_inval(const void *p, u32 len) {
    /* DMA pool is mapped Normal non-cacheable (MAIR attr2). */
    (void)p;
    (void)len;
}

/* ---- xHCI definitions ---------------------------------------------------- */

#define XHCI_MAX_PORTS 8
#define XHCI_MAX_INT 4

#define CAP_CAPLENGTH 0x00
#define CAP_HCSPARAMS1 0x04
#define CAP_HCCPARAMS1 0x10
#define CAP_DBOFF 0x14
#define CAP_RTSOFF 0x18

#define OP_USBCMD 0x00
#define OP_USBSTS 0x04
#define OP_CRCR 0x18
#define OP_DCBAAP 0x30
#define OP_CONFIG 0x38
#define OP_PORTSC(p) (0x400u + ((u32)(p) - 1u) * 0x10u)

#define CMD_RUN (1u << 0)
#define CMD_HCRST (1u << 1)
#define STS_HALT (1u << 0)
#define STS_CNR (1u << 11)

#define PORT_CCS (1u << 0)
#define PORT_PED (1u << 1)
#define PORT_PR (1u << 4)
#define PORT_PP (1u << 9)
#define PORT_SPEED(v) (((v) >> 10) & 0xfu)
#define PORT_CSC (1u << 17)
#define PORT_PEC (1u << 18)
#define PORT_PRC (1u << 21)
#define PORT_RW (PORT_PP | (3u << 14) | (7u << 25))

#define IR0_ERSTSZ 0x28
#define IR0_ERSTBA 0x30
#define IR0_ERDP 0x38
#define ERDP_EHB (1u << 3)

typedef struct {
    u32 d[4];
} trb_t;

#define TRB_NORMAL 1
#define TRB_SETUP 2
#define TRB_DATA 3
#define TRB_STATUS 4
#define TRB_LINK 6
#define TRB_ENABLE_SLOT 9
#define TRB_DISABLE_SLOT 10
#define TRB_ADDR_DEV 11
#define TRB_CONFIG_EP 12
#define TRB_RESET_EP 14
#define TRB_STOP_EP 15
#define TRB_SET_DEQ 16
#define TRB_EVT_XFER 32
#define TRB_EVT_CMD 33

#define TRB_TYPE(t) ((u32)(t) << 10)
#define TRB_TC (1u << 1)
#define TRB_ISP (1u << 2)
#define TRB_CHAIN (1u << 4)
#define TRB_IOC (1u << 5)
#define TRB_IDT (1u << 6)
#define TRB_DIR_IN (1u << 16)
#define TRB_TRT_OUT (2u << 16)
#define TRB_TRT_IN (3u << 16)

#define CC_OK 1
#define CC_SHORT 13
#define CC_STOPPED 26
#define CC_STOPPED_LEN 27

#define RING_TRBS 64
#define RING_BYTES (RING_TRBS * 16)
#define EVT_TRBS 256

/* SC8280XP usb_2 multiport DWC3 + HS PHY/clock handoff.  ExitBootServices
 * tears down the firmware USB stack; unlike the single-port controllers the
 * multiport HS PHYs end up suspended/reset, so root ports read CCS=0. */
#define SC_GCC_BASE            0x00100000ULL
#define SC_GCC_SIZE            0x001f0000UL
#define SC_USB2_HS_PHY_BASE    0x088e7000ULL
#define SC_USB2_HS_PHY_STRIDE  0x1000UL
#define SC_USB2_HS_PHY_COUNT   4u
#define SC_USB2_HS_PHY_SIZE    0x1000UL

#define GCC_USB30_MP_GDSCR     0xab004u
#define GCC_USB30_MP_BCR       0xab000u
#define GCC_USB30_MP_MASTER_CBCR 0xab010u
#define GCC_USB30_MP_SLEEP_CBCR  0xab018u
#define GCC_USB30_MP_MOCK_CBCR   0xab01cu
#define GCC_USB3_MP_PHY_AUX_CBCR 0xab054u
#define GCC_USB3_MP_PHY_COM_AUX_CBCR 0xab058u
#define GCC_USB3_MP_PHY_PIPE0_CBCR 0xab05cu
#define GCC_USB3_MP_PHY_PIPE1_CBCR 0xab064u
#define GCC_AGGRE_USB3_MP_AXI_CBCR 0xab084u
#define GCC_CFG_NOC_USB3_MP_AXI_CBCR 0xab088u
#define GCC_USB3_MP0_CLKREF_CBCR 0x8c03cu
#define GCC_USB3_MP1_CLKREF_CBCR 0x8c040u
#define GCC_USB2_HS0_CLKREF_CBCR 0x8c044u
#define GCC_USB2_HS1_CLKREF_CBCR 0x8c048u
#define GCC_USB2_HS2_CLKREF_CBCR 0x8c04cu
#define GCC_USB2_HS3_CLKREF_CBCR 0x8c050u
#define GCC_SYS_NOC_USB_AXI_CBCR 0x5d000u
#define GCC_AGGRE_USB_NOC_SOUTH_AXI_CBCR 0x5d01cu
#define GCC_AGGRE_USB_NOC_NORTH_AXI_CBCR 0x5d020u
#define GCC_AGGRE_USB_NOC_AXI_CBCR 0x5d024u
#define GCC_QUSB2PHY_HS0_MP_BCR 0x12008u
#define GCC_QUSB2PHY_HS1_MP_BCR 0x1200cu
#define GCC_QUSB2PHY_HS2_MP_BCR 0x12010u
#define GCC_QUSB2PHY_HS3_MP_BCR 0x12014u

#define DWC3_GCTL              0xc110u
#define DWC3_GSNPSID           0xc120u
#define DWC3_GUSB2PHYCFG(n)    (0xc200u + (u32)(n) * 4u)
#define DWC3_GUSB3PIPECTL(n)   (0xc2c0u + (u32)(n) * 4u)
#define DWC3_DCTL              0xc704u
#define DWC3_DSTS              0xc70cu
#define DWC3_GCTL_CORESOFTRESET (1u << 11)
#define DWC3_GCTL_PRTCAP_MASK  (3u << 12)
#define DWC3_GCTL_PRTCAP_HOST  (1u << 12)
#define DWC3_GUSB2PHYCFG_SUSPHY (1u << 6)
#define DWC3_GUSB2PHYCFG_PHYSOFTRST (1u << 31)
#define DWC3_GUSB3PIPECTL_SUSPHY (1u << 17)
#define DWC3_GUSB3PIPECTL_PHYSOFTRST (1u << 31)
#define DWC3_GUSB3PIPECTL_UX_EXIT_PX (1u << 27)
#define DWC3_DCTL_RUN_STOP     (1u << 31)
#define DWC3_DSTS_DEVCTRLHLT   (1u << 22)

#define USB2_PHY_UTMI_CTRL0    0x3cu
#define USB2_PHY_UTMI_CTRL5    0x50u
#define USB2_PHY_HS_CTRL_COMMON0 0x54u
#define USB2_PHY_HS_CTRL_COMMON1 0x58u
#define USB2_PHY_HS_CTRL_COMMON2 0x5cu
#define USB2_PHY_HS_CTRL1      0x60u
#define USB2_PHY_HS_CTRL2      0x64u
#define USB2_PHY_CFG0          0x94u
#define USB2_PHY_REFCLK_CTRL   0xa0u

/* usb_2 QMP USB3 UNI PHY (sc8280xp), Linux phy-qcom-qmp-usb.c v5 tables. */
#define SC_USB2_QMP_PHY0_BASE  0x088ef000ULL
#define SC_USB2_QMP_PHY1_BASE  0x088f1000ULL
#define SC_USB2_QMP_PHY_SIZE   0x2000UL
#define GCC_USB3_UNIPHY_MP0_BCR     0x50018u
#define GCC_USB3_UNIPHY_MP1_BCR     0x5001cu
#define GCC_USB3UNIPHY_PHY_MP0_BCR  0x50020u
#define GCC_USB3UNIPHY_PHY_MP1_BCR  0x50024u
#define GCC_USB3_MP_PHY_PIPE0_CBCR  0xab05cu
#define GCC_USB3_MP_PHY_PIPE0_SRC   0xab060u
#define GCC_USB3_MP_PHY_PIPE1_CBCR  0xab064u
#define GCC_USB3_MP_PHY_PIPE1_SRC   0xab068u
#define GCC_USB3_MP_PHY_AUX_SRC     0xab06cu

#define QMP_USB_PCS_OFF        0x0200u
#define QMP_USB_TX_OFF         0x0e00u
#define QMP_USB_RX_OFF         0x1000u
#define QMP_USB_PCS_USB_OFF    0x1200u
#define QMP_PCS_SW_RESET       0x000u
#define QMP_PCS_STATUS1        0x014u
#define QMP_PCS_POWER_DOWN     0x040u
#define QMP_PCS_START_CTRL     0x044u
#define QMP_PCS_PHYSTATUS      (1u << 6)

struct qmp_reg {
    u32 off;
    u32 val;
};

static const struct qmp_reg qmp_serdes_tbl[] = {
    {0x094, 0x1a}, {0x1bc, 0x11}, {0x158, 0x01}, {0x0bc, 0x82},
    {0x0cc, 0xab}, {0x0d0, 0xea}, {0x0d4, 0x02}, {0x1ac, 0xca},
    {0x1b0, 0x1e}, {0x074, 0x06}, {0x07c, 0x16}, {0x084, 0x36},
    {0x110, 0x24}, {0x0b0, 0x34}, {0x0ac, 0x14}, {0x0a4, 0x04},
    {0x050, 0x0a}, {0x11c, 0x02}, {0x118, 0x24}, {0x16c, 0x08},
    {0x0c4, 0x82}, {0x0d8, 0xab}, {0x0dc, 0xea}, {0x0e0, 0x02},
    {0x0b8, 0x82}, {0x0b4, 0x34}, {0x078, 0x06}, {0x080, 0x16},
    {0x088, 0x36}, {0x1b4, 0xca}, {0x1b8, 0x1e}, {0x010, 0x01},
    {0x01c, 0x31}, {0x020, 0x01}, {0x030, 0xde}, {0x034, 0x07},
    {0x024, 0xde}, {0x028, 0x07}, {0x10c, 0x02},
};
static const struct qmp_reg qmp_tx_tbl[] = {
    {0x084, 0xa5}, {0x088, 0x82}, {0x08c, 0x3f}, {0x090, 0x3f},
    {0x0e4, 0x21}, {0x03c, 0x10}, {0x040, 0x0e},
};
static const struct qmp_reg qmp_rx_tbl[] = {
    {0x16c, 0xdc}, {0x168, 0xbd}, {0x164, 0xff}, {0x160, 0x7f},
    {0x15c, 0xff}, {0x180, 0xa9}, {0x17c, 0x7b}, {0x178, 0xe4},
    {0x174, 0x24}, {0x170, 0x64}, {0x044, 0x99}, {0x04c, 0x08},
    {0x050, 0x08}, {0x054, 0x00}, {0x058, 0x04}, {0x030, 0x2f},
    {0x03c, 0xff}, {0x040, 0x0f}, {0x014, 0x0a}, {0x0d4, 0x54},
    {0x0d8, 0x0f}, {0x0ec, 0x0f}, {0x0f4, 0x0a}, {0x110, 0x47},
    {0x114, 0x80}, {0x11c, 0x04}, {0x124, 0x0e}, {0x1a4, 0x38},
    {0x014, 0x05}, {0x0dc, 0x00}, {0x118, 0x00},
};
static const struct qmp_reg qmp_pcs_tbl[] = {
    {0x0c4, 0xd0}, {0x0c8, 0x07}, {0x0cc, 0x20}, {0x0d8, 0x13},
    {0x190, 0xe7}, {0x194, 0x03}, {0x188, 0xaa}, {0x1d0, 0x0c},
    {0x1b0, 0x0a}, {0x1c0, 0x88}, {0x1c4, 0x13}, {0x1dc, 0x4b},
    {0x1ec, 0x10}, {0x0dc, 0x21},
};
static const struct qmp_reg qmp_pcs_usb_tbl[] = {
    {0x03c, 0x07}, {0x018, 0xf8},
};

/* RPMh power rails for the hc2 (usb_2 MP) HS/QMP PHYs.  Use the second
 * active TCS (TCS1) so PCIe's TCS0 voter in the wlan process cannot race. */
#define SC_CMD_DB_PHYS         0x80860000ULL
#define SC_CMD_DB_SIZE         0x20000u
#define SC_RSC_PHYS            0x18220000ULL
#define SC_RSC_SIZE            0x10000u
#define SC_RSC_TCS_OFFSET      0x0d00u
#define SC_RSC_TCS1_OFFSET     (SC_RSC_TCS_OFFSET + 0x2a0u)
#define SC_RSC_IRQ_ENABLE      0x00u
#define SC_RSC_IRQ_STATUS      0x04u
#define SC_RSC_IRQ_CLEAR       0x08u
#define SC_RSC_IRQ_TCS1        (1u << 1)
#define CMD_DB_MAGIC           0x0c0330dbu
#define CMD_DB_DATA_OFFSET     144u
#define CMD_DB_RSC_OFFSET      8u
#define CMD_DB_RSC_SIZE        16u
#define CMD_DB_ENTRY_SIZE      24u
#define CMD_DB_MAX_SLAVES      8u

typedef struct {
    u8 ep;
    u8 dci;
    u8 open;
    u8 busy;
    u8 done;
    u8 need_reset;
    u8 code;
    u8 interval;
    u16 mps;
    u16 planned;
    u32 len;
    trb_t *ring;
    u64 ring_phys;
    u32 enq;
    u32 cycle;
    u8 *data;
    u64 data_phys;
    u64 trb;
    u32 fail_tick;
    u32 err_log;
    u32 ok_count;
} xhci_int_t;

typedef struct {
    u64 mmio;
    u32 caplen;
    u32 maxports;
    u32 maxslots;
    u32 csz;
    u64 op;
    u64 rt;
    u64 db;
    int present;
    int id;

    u64 *dcbaa;
    u64 dcbaa_phys;
    trb_t *cmd;
    u64 cmd_phys;
    u32 cmd_enq;
    u32 cmd_cycle;
    u64 cmd_trb;
    volatile u32 cmd_done;
    u32 cmd_code;
    u32 cmd_slot;

    trb_t *evt;
    u64 evt_phys;
    u32 evt_deq;
    u32 evt_cycle;
    u64 erst_phys;

    int dev;
    u8 addrs[8];
    int naddr;
    u8 slot;
    u8 port;
    u8 speed;
    u8 addr;
    u8 hw_addr;
    u16 mps0;
    u8 *devctx;
    u8 *inctx;
    u64 devctx_phys;
    u64 inctx_phys;
    trb_t *ep0;
    u64 ep0_phys;
    u32 ep0_enq;
    u32 ep0_cycle;
    u8 *ctrl;
    u64 ctrl_phys;
    u32 int_fail_tick;
    u32 int_gr_next;

    xhci_int_t ints[XHCI_MAX_INT];

    u64 xfer_trb;
    volatile u32 xfer_done;
    u32 xfer_code;
    u32 xfer_len;
    u32 xfer_planned;
    u32 short_res;
    u64 ctrl_data_trb;
    volatile u32 ctrl_data_done;
    u32 ctrl_data_len;
    u32 ctrl_data_planned;

    trb_t *bin;
    u64 bin_phys;
    u32 bin_enq;
    u32 bin_cycle;
    u8 bin_dci;
    u16 bin_mps;
    trb_t *bout;
    u64 bout_phys;
    u32 bout_enq;
    u32 bout_cycle;
    u8 bout_dci;
    u16 bout_mps;
    int bulk_open;
    u8 storage_addr;
    u8 storage_intf;
    u8 storage_ep_in;
    u8 storage_ep_out;
    u8 *xbuf;
    u32 xbuf_size;
    u64 xbuf_phys;
    u8 *botbuf;
    u64 botbuf_phys;
    u32 bot_tag;
    u32 bot_op;
    u64 bot_lba;
    u32 bot_blocks;
    u32 bot_fail;
    u32 evt_seen;
    u32 evt_fallback;
    u32 evt_wraps;
    u32 sector_size;
    u64 sectors;
} xhci_t;

static xhci_t g_hcs[3];
static xhci_t *g_active;
static usb_xhci_device_t *g_devices;
static usb_xhci_device_t *g_hubs;
static u8 g_port_up[8];
static u8 g_next_addr = 1;
static int g_inited;
static int g_ready;
static unsigned int g_controller_mask;

static const u64 g_hc_base[3] = {
    USB_XHCI_HC0_BASE, USB_XHCI_HC1_BASE, USB_XHCI_HC2_BASE
};

static const char *hc_name(const xhci_t *h) {
    if (h->id == 0) return "hc0";
    if (h->id == 1) return "hc1";
    return "hc2";
}

static inline u32 rd(u64 a) {
    return *(volatile u32 *)(unsigned long)a;
}

static inline void wr(u64 a, u32 v) {
    *(volatile u32 *)(unsigned long)a = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void wr64(u64 a, u64 v) {
    wr(a, (u32)v);
    wr(a + 4, (u32)(v >> 32));
}

/* ---- xHCI rings/events/commands ----------------------------------------- */

static u64 ring_push(trb_t *ring, u64 bus, u32 *enq, u32 *cycle, u32 d0,
                     u32 d1, u32 d2, u32 d3) {
    u32 i = *enq;
    u64 trb_bus = bus + (u64)i * 16u;
    ring[i].d[0] = d0;
    ring[i].d[1] = d1;
    ring[i].d[2] = d2;
    __asm__ volatile("dmb sy" ::: "memory");
    ring[i].d[3] = d3 | *cycle;
    (*enq)++;
    if (*enq == RING_TRBS - 1) {
        ring[RING_TRBS - 1].d[0] = (u32)bus;
        ring[RING_TRBS - 1].d[1] = (u32)(bus >> 32);
        ring[RING_TRBS - 1].d[2] = 0;
        __asm__ volatile("dmb sy" ::: "memory");
        ring[RING_TRBS - 1].d[3] = TRB_TYPE(TRB_LINK) | TRB_TC | *cycle;
        *enq = 0;
        *cycle ^= 1;
    }
    return trb_bus;
}

static void doorbell(xhci_t *h, u32 slot, u32 val) {
    __asm__ volatile("dmb sy" ::: "memory");
    wr(h->db + slot * 4u, val);
    (void)rd(h->db + slot * 4u);
}

static void event_one(xhci_t *h, u32 d0, u32 d1, u32 d2, u32 d3) {
    u32 type = (d3 >> 10) & 0x3fu;
    if (type == TRB_EVT_CMD) {
        u64 trb = (u64)d0 | ((u64)d1 << 32);
        if (trb == h->cmd_trb) {
            h->cmd_code = d2 >> 24;
            h->cmd_slot = d3 >> 24;
            h->cmd_done = 1;
        }
    } else if (type == TRB_EVT_XFER) {
        u32 code = d2 >> 24;
        u32 resid = d2 & 0xffffffu;
        u64 trb = (u64)d0 | ((u64)d1 << 32);
        if (h->ctrl_data_trb != 0 && trb == h->ctrl_data_trb) {
            if (code == CC_SHORT) {
                h->ctrl_data_len = h->ctrl_data_planned - resid;
            } else if (code == CC_OK) {
                h->ctrl_data_len = h->ctrl_data_planned;
            } else {
                h->ctrl_data_len = 0;
            }
            h->ctrl_data_done = 1;
        } else if (trb == h->xfer_trb) {
            h->xfer_code = code;
            if (code == CC_SHORT) {
                h->xfer_len = h->xfer_planned - resid;
            } else if (code == CC_OK) {
                h->xfer_len = h->xfer_planned;
            } else {
                h->xfer_len = 0;
            }
            h->xfer_done = 1;
        } else {
            int i;
            int hit = 0;
            for (i = 0; i < XHCI_MAX_INT; i++) {
                xhci_int_t *ie = &h->ints[i];
                if (!ie->open || !ie->busy || trb != ie->trb) {
                    continue;
                }
                ie->code = (u8)code;
                if (code == CC_SHORT || code == CC_OK) {
                    ie->len = ie->planned - resid;
                } else {
                    ie->len = 0;
                }
                ie->done = 1;
                hit = 1;
                break;
            }
            if (!hit && code == CC_SHORT) {
                h->short_res = resid;
            }
        }
    }
}

static int event_fresh(xhci_t *h, trb_t *e) {
    dma_inval(e, sizeof(*e));
    /* Strictly honour the producer/consumer cycle bit.  Accepting a stale
     * event just because its TRB address matches the current transfer can
     * complete a transfer before the device has written its data. */
    return (e->d[3] & 1u) == h->evt_cycle;
}

static void events(xhci_t *h) {
    int n = 0;
    while (n++ < EVT_TRBS) {
        trb_t *e = &h->evt[h->evt_deq];
        if (!event_fresh(h, e)) {
            break;
        }
        event_one(h, e->d[0], e->d[1], e->d[2], e->d[3]);
        h->evt_seen++;
        h->evt_deq++;
        if (h->evt_deq == EVT_TRBS) {
            h->evt_deq = 0;
            h->evt_cycle ^= 1;
            h->evt_wraps++;
        }
    }
    if (n > 1) {
        wr64(h->rt + IR0_ERDP,
             (h->evt_phys + (u64)h->evt_deq * 16u) | ERDP_EHB);
        (void)rd(h->rt + IR0_ERDP);
    }
}

static int xhci_cmd(xhci_t *h, u32 d0, u32 d1, u32 d2, u32 d3) {
    u32 t0, spins = 0;
    h->cmd_done = 0;
    h->cmd_trb = ring_push(h->cmd, h->cmd_phys, &h->cmd_enq, &h->cmd_cycle,
                           d0, d1, d2, d3);
    doorbell(h, 0, 0);
    t0 = sc_now_ms();
    while (!h->cmd_done) {
        events(h);
        if (h->cmd_done) {
            break;
        }
        if (sc_elapsed_ms(t0, 100u) || ++spins > 100000u) {
            break;
        }
        sc_delay_us(100);
    }
    return h->cmd_done ? (int)h->cmd_code : -1;
}

static int xhci_halt_reset(xhci_t *h) {
    u32 t0, spins = 0;
    wr(h->op + OP_USBCMD, rd(h->op + OP_USBCMD) & ~CMD_RUN);
    t0 = sc_now_ms();
    while (!(rd(h->op + OP_USBSTS) & STS_HALT)) {
        if (sc_elapsed_ms(t0, 100u) || ++spins > 100000u) {
            usb_xhci_log("[usb] %s halt timeout cmd=%08x sts=%08x\n",
                         hc_name(h), rd(h->op + OP_USBCMD),
                         rd(h->op + OP_USBSTS));
            return -1;
        }
        sc_delay_us(100);
    }
    wr(h->op + OP_USBCMD, CMD_HCRST);
    t0 = sc_now_ms();
    spins = 0;
    while ((rd(h->op + OP_USBCMD) & CMD_HCRST) ||
           (rd(h->op + OP_USBSTS) & STS_CNR)) {
        if (sc_elapsed_ms(t0, 100u) || ++spins > 100000u) {
            usb_xhci_log("[usb] %s reset timeout cmd=%08x sts=%08x\n",
                         hc_name(h), rd(h->op + OP_USBCMD),
                         rd(h->op + OP_USBSTS));
            return -1;
        }
        sc_delay_us(100);
    }
    return 0;
}

static u32 xhci_pick_page_size(u64 op) {
    u32 bits = rd(op + 0x08);
    if (bits == 0 || bits == 0xffffffffu) {
        return 4096;
    }
    for (u32 shift = 12; shift < 32; shift++) {
        if (bits & (1u << (shift - 12))) {
            return 1u << shift;
        }
    }
    return 4096;
}

static void usb_gcc_set_branch(u64 gcc, u32 offset, int on) {
    u32 v = rd(gcc + offset);
    if (on) {
        v |= 1u;
    } else {
        v &= ~1u;
    }
    wr(gcc + offset, v);
}

static int usb_gcc_wait_branch(u64 gcc, u32 offset, unsigned tries) {
    for (unsigned i = 0; i < tries; i++) {
        if (!(rd(gcc + offset) & (1u << 31))) {
            return 0;
        }
        sc_delay_us(200);
    }
    return -1;
}

static void usb_gcc_enable_branch(u64 gcc, u32 offset) {
    u32 v = rd(gcc + offset);
    if (!(v & 1u)) {
        wr(gcc + offset, v | 1u);
    }
    for (unsigned i = 0; i < 200; i++) {
        if (!(rd(gcc + offset) & (1u << 31))) {
            return;
        }
        sc_delay_us(100);
    }
}

static void usb_hs_phy_write_mask(u64 base, u32 offset, u32 mask, u32 val) {
    u32 v = rd(base + offset);
    v = (v & ~mask) | (val & mask);
    wr(base + offset, v);
}

static u64 g_cmd_db_va;
static u64 g_rsc_va;
static u32 g_rpmh_control;
static u32 g_rpmh_status;
static u32 g_rpmh_cmd_enable;
static u32 g_rpmh_msg;

static uint16_t usb_cmd_db16(u32 offset) {
    u32 value = rd(g_cmd_db_va + (offset & ~3u));
    return (uint16_t)((value >> ((offset & 2u) * 8u)) & 0xffffu);
}

static u32 usb_cmd_db_resource(const char *name) {
    unsigned name_len = 0;
    while (name[name_len]) {
        name_len++;
    }
    if (!g_cmd_db_va || name_len > 8 ||
        rd(g_cmd_db_va + 4) != CMD_DB_MAGIC) {
        return 0;
    }
    for (unsigned bank = 0; bank < CMD_DB_MAX_SLAVES; bank++) {
        unsigned header = CMD_DB_RSC_OFFSET + bank * CMD_DB_RSC_SIZE;
        if (!usb_cmd_db16(header)) {
            break;
        }
        unsigned start = CMD_DB_DATA_OFFSET + usb_cmd_db16(header + 2);
        unsigned count = usb_cmd_db16(header + 6);
        if (start >= SC_CMD_DB_SIZE ||
            count > (SC_CMD_DB_SIZE - start) / CMD_DB_ENTRY_SIZE) {
            return 0;
        }
        for (unsigned i = 0; i < count; i++) {
            unsigned entry = start + i * CMD_DB_ENTRY_SIZE;
            unsigned j;
            for (j = 0; j < 8; j++) {
                u32 value = rd(g_cmd_db_va + (entry + (j & ~3u)));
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

static int usb_rpmh_sync(u64 address, u32 value) {
    wr(address, value);
    for (unsigned i = 0; i < 1000; i++) {
        if (rd(address) == value) {
            return 0;
        }
        sc_delay_us(1000);
    }
    return -1;
}

static int usb_rpmh_write(u32 address, u32 value) {
    u64 tcs = g_rsc_va + SC_RSC_TCS1_OFFSET;
    u64 msg = tcs + g_rpmh_msg;
    u64 irq_enable = g_rsc_va + SC_RSC_TCS_OFFSET + SC_RSC_IRQ_ENABLE;
    u64 irq_status = g_rsc_va + SC_RSC_TCS_OFFSET + SC_RSC_IRQ_STATUS;
    u64 irq_clear = g_rsc_va + SC_RSC_TCS_OFFSET + SC_RSC_IRQ_CLEAR;
    u32 saved_msg[3] = {rd(msg), rd(msg + 4), rd(msg + 8)};
    u32 control = rd(tcs + g_rpmh_control);
    u32 status = rd(tcs + g_rpmh_status);
    u32 cmd_enable = rd(tcs + g_rpmh_cmd_enable);
    if (!(status & 1u)) {
        usb_xhci_log("[usb] hc2 RPMh TCS1 busy status=%08x\n", status);
        return -1;
    }
    if (control & ((1u << 16) | (1u << 24))) {
        if (control & (1u << 24)) {
            control &= ~(1u << 24);
            if (usb_rpmh_sync(tcs + g_rpmh_control, control)) {
                return -1;
            }
        }
        if (control & (1u << 16)) {
            control &= ~(1u << 16);
            if (usb_rpmh_sync(tcs + g_rpmh_control, control)) {
                return -1;
            }
        }
    }
    u32 idle_control = control & ~((1u << 16) | (1u << 24));
    if (rd(irq_status) & SC_RSC_IRQ_TCS1) {
        wr(irq_clear, SC_RSC_IRQ_TCS1);
        for (unsigned i = 0; i < 1000 && (rd(irq_status) & SC_RSC_IRQ_TCS1);
             i++) {
            sc_delay_us(1000);
        }
        if (rd(irq_status) & SC_RSC_IRQ_TCS1) {
            return -1;
        }
    }
    if (cmd_enable && usb_rpmh_sync(tcs + g_rpmh_cmd_enable, 0)) {
        return -1;
    }
    if (usb_rpmh_sync(tcs + g_rpmh_control, idle_control)) {
        return -1;
    }
    wr(irq_clear, SC_RSC_IRQ_TCS1);
    wr(irq_enable, rd(irq_enable) | SC_RSC_IRQ_TCS1);
    wr(msg, 0x00010108u);
    wr(msg + 4, address);
    wr(msg + 8, value);
    if (usb_rpmh_sync(tcs + g_rpmh_cmd_enable, 1) ||
        usb_rpmh_sync(tcs + g_rpmh_control, idle_control | (1u << 16))) {
        return -1;
    }
    wr(tcs + g_rpmh_control, idle_control | (1u << 16) | (1u << 24));
    for (unsigned i = 0; i < 2000 && !(rd(irq_status) & SC_RSC_IRQ_TCS1);
         i++) {
        sc_delay_us(1000);
    }
    if (!(rd(irq_status) & SC_RSC_IRQ_TCS1)) {
        usb_xhci_log("[usb] hc2 RPMh TCS1 IRQ timeout addr=%08x\n", address);
        return -1;
    }
    if (usb_rpmh_sync(tcs + g_rpmh_control, idle_control | (1u << 16)) ||
        usb_rpmh_sync(tcs + g_rpmh_control, idle_control) ||
        usb_rpmh_sync(tcs + g_rpmh_cmd_enable, 0)) {
        return -1;
    }
    wr(msg, saved_msg[0]);
    wr(msg + 4, saved_msg[1]);
    wr(msg + 8, saved_msg[2]);
    wr(irq_clear, SC_RSC_IRQ_TCS1);
    for (unsigned i = 0; i < 1000; i++) {
        if (!(rd(irq_status) & SC_RSC_IRQ_TCS1) &&
            (rd(tcs + g_rpmh_status) & 1u)) {
            return 0;
        }
        sc_delay_us(1000);
    }
    return -1;
}

static void usb_rpmh_supply(const char *name, unsigned millivolts) {
    u32 address = usb_cmd_db_resource(name);
    if (!address || (address & 15u) || (address >> 16) != 4u) {
        usb_xhci_log("[usb] hc2 RPMh resource %s unavailable (%08x)\n",
                     name, address);
        return;
    }
    if (usb_rpmh_write(address, millivolts) ||
        usb_rpmh_write(address + 8, 7) ||
        usb_rpmh_write(address + 4, 1)) {
        usb_xhci_log("[usb] hc2 RPMh rail %s=%umV failed\n", name, millivolts);
        return;
    }
    usb_xhci_log("[usb] hc2 RPMh rail %s=%umV enabled\n", name, millivolts);
}

static void usb_hc2_power_rails(void) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    long cmd_db = rt_map_noncache(SC_CMD_DB_PHYS, SC_CMD_DB_SIZE);
    long rsc = rt_map_device(SC_RSC_PHYS, SC_RSC_SIZE);
    if (cmd_db <= 0 || rsc <= 0) {
        usb_xhci_log("[usb] hc2 RPMh map failed cmd=%ld rsc=%ld\n",
                     cmd_db, rsc);
        return;
    }
    g_cmd_db_va = (u64)(unsigned long)cmd_db;
    g_rsc_va = (u64)(unsigned long)rsc;
    u32 id = rd(g_rsc_va);
    unsigned major = (id >> 16) & 0xffu;
    if (major == 2) {
        g_rpmh_control = 0x14;
        g_rpmh_status = 0x18;
        g_rpmh_cmd_enable = 0x1c;
        g_rpmh_msg = 0x30;
    } else if (major == 3) {
        g_rpmh_control = 0x24;
        g_rpmh_status = 0x28;
        g_rpmh_cmd_enable = 0x2c;
        g_rpmh_msg = 0x34;
    } else {
        usb_xhci_log("[usb] hc2 RPMh unsupported RSC id=%08x\n", id);
        return;
    }
    usb_rpmh_supply("ldod6", 880);
    usb_rpmh_supply("ldoc1", 1800);
    usb_rpmh_supply("ldod7", 3072);
    usb_rpmh_supply("ldoc8", 1800);
    usb_rpmh_supply("ldod2", 3072);
    usb_rpmh_supply("ldod4", 1200);
    usb_rpmh_supply("ldob1", 912);
    usb_rpmh_supply("ldod8", 912);
    sc_delay_us(5000);
}

static void usb_hs_phy_init_one(u64 base, unsigned index) {
    /* Linux phy-qcom-snps-femto-v2 qcom_snps_hsphy_init() sequence.  CFG0 bit1
     * (UTMI_PHY_CMN_CTRL_OVERRIDE_EN) gates all the COMMON/REFCLK tuning
     * writes below; writing bit0 instead left the PHY unconfigured. */
    usb_hs_phy_write_mask(base, USB2_PHY_CFG0, 2u, 2u);
    usb_hs_phy_write_mask(base, USB2_PHY_UTMI_CTRL5, 1u << 1, 1u << 1);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL_COMMON0, 0x70u, 0);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL_COMMON1, 1u << 5, 1u << 5);
    usb_hs_phy_write_mask(base, USB2_PHY_REFCLK_CTRL, 3u, 2u);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL_COMMON1, 1u << 4, 1u << 4);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL1, 1u, 1u);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL_COMMON2, 1u, 1u);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL2, (1u << 2) | (1u << 3),
                          (1u << 2) | (1u << 3));
    usb_hs_phy_write_mask(base, USB2_PHY_UTMI_CTRL0, 1u, 1u);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL_COMMON0, 1u << 2, 0);
    usb_hs_phy_write_mask(base, USB2_PHY_UTMI_CTRL5, 1u << 1, 0);
    usb_hs_phy_write_mask(base, USB2_PHY_HS_CTRL2, 1u << 3, 0);
    usb_hs_phy_write_mask(base, USB2_PHY_CFG0, 2u, 0);
    usb_xhci_log("[usb] hc2 hsphy%u ctrl=%08x common0=%08x\n", index,
                 rd(base + USB2_PHY_UTMI_CTRL0),
                 rd(base + USB2_PHY_HS_CTRL_COMMON0));
}

static void usb_qmp_write_table(u64 base, const struct qmp_reg *tbl,
                                unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        wr(base + tbl[i].off, tbl[i].val);
    }
}

static int usb_qmp_phy_init_one(u64 gcc, unsigned index, u64 phys) {
    long mapped = rt_map_device(phys, SC_USB2_QMP_PHY_SIZE);
    if (mapped <= 0) {
        usb_xhci_log("[usb] hc2 qmp%u map failed %ld\n", index, mapped);
        return -1;
    }
    u64 base = (u64)(unsigned long)mapped;
    u64 pcs = base + QMP_USB_PCS_OFF;
    u32 bcr_phy = index ? GCC_USB3_UNIPHY_MP1_BCR
                        : GCC_USB3_UNIPHY_MP0_BCR;
    u32 bcr_phyphy = index ? GCC_USB3UNIPHY_PHY_MP1_BCR
                           : GCC_USB3UNIPHY_PHY_MP0_BCR;
    u32 bcr_pipe = index ? GCC_USB3_MP_PHY_PIPE1_CBCR
                         : GCC_USB3_MP_PHY_PIPE0_CBCR;
    u32 mux_pipe = index ? GCC_USB3_MP_PHY_PIPE1_SRC
                         : GCC_USB3_MP_PHY_PIPE0_SRC;
    u32 bcr_ref = index ? GCC_USB3_MP1_CLKREF_CBCR
                        : GCC_USB3_MP0_CLKREF_CBCR;

    usb_gcc_enable_branch(gcc, bcr_ref);
    usb_gcc_enable_branch(gcc, GCC_USB3_MP_PHY_AUX_CBCR);
    usb_gcc_enable_branch(gcc, GCC_USB3_MP_PHY_COM_AUX_CBCR);

    usb_gcc_set_branch(gcc, bcr_phyphy, 1);
    usb_gcc_set_branch(gcc, bcr_phy, 1);
    sc_delay_us(1000);
    usb_gcc_set_branch(gcc, bcr_phyphy, 0);
    usb_gcc_set_branch(gcc, bcr_phy, 0);
    sc_delay_us(1000);

    /* qmp_usb_init(): bring PCS out of power-down before loading tables. */
    wr(pcs + QMP_PCS_POWER_DOWN, rd(pcs + QMP_PCS_POWER_DOWN) | 1u);

    usb_qmp_write_table(base, qmp_serdes_tbl,
                        sizeof(qmp_serdes_tbl) / sizeof(qmp_serdes_tbl[0]));

    /* Select the QMP PHY pipe clock as GCC parent and gate it to DWC3. */
    wr(gcc + mux_pipe, rd(gcc + mux_pipe) & ~3u);
    usb_gcc_set_branch(gcc, bcr_pipe, 1);

    usb_qmp_write_table(base + QMP_USB_TX_OFF, qmp_tx_tbl,
                        sizeof(qmp_tx_tbl) / sizeof(qmp_tx_tbl[0]));
    usb_qmp_write_table(base + QMP_USB_RX_OFF, qmp_rx_tbl,
                        sizeof(qmp_rx_tbl) / sizeof(qmp_rx_tbl[0]));
    usb_qmp_write_table(pcs, qmp_pcs_tbl,
                        sizeof(qmp_pcs_tbl) / sizeof(qmp_pcs_tbl[0]));
    usb_qmp_write_table(base + QMP_USB_PCS_USB_OFF, qmp_pcs_usb_tbl,
                        sizeof(qmp_pcs_usb_tbl) / sizeof(qmp_pcs_usb_tbl[0]));

    wr(pcs + QMP_PCS_SW_RESET, rd(pcs + QMP_PCS_SW_RESET) & ~1u);
    wr(pcs + QMP_PCS_START_CTRL, rd(pcs + QMP_PCS_START_CTRL) | 3u);

    u32 status = 0;
    for (unsigned i = 0; i < 100; i++) {
        status = rd(pcs + QMP_PCS_STATUS1);
        if (!(status & QMP_PCS_PHYSTATUS)) {
            break;
        }
        sc_delay_us(200);
    }
    if (usb_gcc_wait_branch(gcc, bcr_pipe, 100) != 0) {
        usb_xhci_log("[usb] hc2 qmp%u pipe clock not ready cbcr=%08x\n",
                     index, rd(gcc + bcr_pipe));
    }
    usb_xhci_log("[usb] hc2 qmp%u pcs=%08x start=%08x status=%08x pipe=%08x\n",
                 index, rd(pcs + QMP_PCS_POWER_DOWN),
                 rd(pcs + QMP_PCS_START_CTRL), status, rd(gcc + bcr_pipe));
    return (status & QMP_PCS_PHYSTATUS) ? -1 : 0;
}

static void usb_hc2_soc_prepare(void) {
    static int prepared;
    static u64 gcc_va;
    if (prepared) {
        return;
    }
    prepared = 1;
    usb_hc2_power_rails();
    long gcc = rt_map_device(SC_GCC_BASE, SC_GCC_SIZE);
    if (gcc <= 0) {
        usb_xhci_log("[usb] hc2 gcc map failed %ld\n", gcc);
        return;
    }
    gcc_va = (u64)(unsigned long)gcc;
    u32 gdsc = rd(gcc_va + GCC_USB30_MP_GDSCR);
    usb_xhci_log("[usb] hc2 gcc gdsc=%08x mpclk=%08x/%08x/%08x clkref=%08x/%08x/%08x/%08x\n",
                 gdsc, rd(gcc_va + GCC_USB30_MP_MASTER_CBCR),
                 rd(gcc_va + GCC_USB30_MP_MOCK_CBCR),
                 rd(gcc_va + GCC_USB30_MP_SLEEP_CBCR),
                 rd(gcc_va + GCC_USB2_HS0_CLKREF_CBCR),
                 rd(gcc_va + GCC_USB2_HS1_CLKREF_CBCR),
                 rd(gcc_va + GCC_USB2_HS2_CLKREF_CBCR),
                 rd(gcc_va + GCC_USB2_HS3_CLKREF_CBCR));
    if (!(gdsc & (1u << 31))) {
        wr(gcc_va + GCC_USB30_MP_GDSCR, (gdsc & ~1u) | (1u << 11));
        for (unsigned i = 0; i < 200; i++) {
            if (rd(gcc_va + GCC_USB30_MP_GDSCR) & (1u << 31)) {
                break;
            }
            sc_delay_us(100);
        }
    }
    usb_gcc_enable_branch(gcc_va, GCC_SYS_NOC_USB_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_AGGRE_USB_NOC_SOUTH_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_AGGRE_USB_NOC_NORTH_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_AGGRE_USB_NOC_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB30_MP_MASTER_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB30_MP_SLEEP_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB30_MP_MOCK_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_AGGRE_USB3_MP_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_CFG_NOC_USB3_MP_AXI_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB3_MP0_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB3_MP1_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB2_HS0_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB2_HS1_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB2_HS2_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB2_HS3_CLKREF_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB3_MP_PHY_AUX_CBCR);
    usb_gcc_enable_branch(gcc_va, GCC_USB3_MP_PHY_COM_AUX_CBCR);

    u32 bcr = rd(gcc_va + GCC_USB30_MP_BCR);
    wr(gcc_va + GCC_USB30_MP_BCR, bcr | 1u);
    sc_delay_us(1000);
    wr(gcc_va + GCC_USB30_MP_BCR, rd(gcc_va + GCC_USB30_MP_BCR) & ~1u);
    sc_delay_us(1000);
    usb_xhci_log("[usb] hc2 gcc gdsc=%08x mp=%08x aux=%08x/%08x pipe=%08x/%08x\n",
                 rd(gcc_va + GCC_USB30_MP_GDSCR),
                 rd(gcc_va + GCC_USB30_MP_MASTER_CBCR),
                 rd(gcc_va + GCC_USB3_MP_PHY_AUX_CBCR),
                 rd(gcc_va + GCC_USB3_MP_PHY_COM_AUX_CBCR),
                 rd(gcc_va + GCC_USB3_MP_PHY_PIPE0_CBCR),
                 rd(gcc_va + GCC_USB3_MP_PHY_PIPE1_CBCR));

    long phy = rt_map_device(SC_USB2_HS_PHY_BASE,
                             SC_USB2_HS_PHY_STRIDE * SC_USB2_HS_PHY_COUNT);
    if (phy <= 0) {
        usb_xhci_log("[usb] hc2 hsphy map failed %ld\n", phy);
        return;
    }
    u64 phy_va = (u64)(unsigned long)phy;
    static const u32 hs_bcr[SC_USB2_HS_PHY_COUNT] = {
        GCC_QUSB2PHY_HS0_MP_BCR, GCC_QUSB2PHY_HS1_MP_BCR,
        GCC_QUSB2PHY_HS2_MP_BCR, GCC_QUSB2PHY_HS3_MP_BCR,
    };
    for (unsigned i = 0; i < SC_USB2_HS_PHY_COUNT; i++) {
        wr(gcc_va + hs_bcr[i], rd(gcc_va + hs_bcr[i]) | 1u);
        sc_delay_us(200);
        wr(gcc_va + hs_bcr[i], rd(gcc_va + hs_bcr[i]) & ~1u);
        sc_delay_us(200);
        usb_hs_phy_init_one(phy_va + (u64)i * SC_USB2_HS_PHY_STRIDE, i);
    }

    (void)usb_qmp_phy_init_one(gcc_va, 0, SC_USB2_QMP_PHY0_BASE);
    (void)usb_qmp_phy_init_one(gcc_va, 1, SC_USB2_QMP_PHY1_BASE);
    usb_xhci_log("[usb] hc2 qmp auxsrc=%08x/%08x pipe_mux=%08x/%08x\n",
                 rd(gcc_va + GCC_USB3_MP_PHY_AUX_SRC),
                 rd(gcc_va + GCC_USB3_MP_PHY_AUX_SRC + 4),
                 rd(gcc_va + GCC_USB3_MP_PHY_PIPE0_SRC),
                 rd(gcc_va + GCC_USB3_MP_PHY_PIPE1_SRC));
    sc_delay_us(50000);
}

static void usb_dwc3_host_prepare(u64 base, int id) {
    const char *name = id == 0 ? "hc0" : (id == 1 ? "hc1" : "hc2");
    u32 gctl = rd(base + DWC3_GCTL);
    usb_xhci_log("[usb] %s dwc3 id=%08x gctl=%08x cfg=%08x/%08x/%08x/%08x pipe=%08x/%08x\n",
                 name, rd(base + DWC3_GSNPSID),
                 gctl, rd(base + DWC3_GUSB2PHYCFG(0)),
                 rd(base + DWC3_GUSB2PHYCFG(1)),
                 rd(base + DWC3_GUSB2PHYCFG(2)),
                 rd(base + DWC3_GUSB2PHYCFG(3)),
                 rd(base + DWC3_GUSB3PIPECTL(0)),
                 rd(base + DWC3_GUSB3PIPECTL(1)));
    if ((gctl & DWC3_GCTL_PRTCAP_MASK) != DWC3_GCTL_PRTCAP_HOST) {
        u32 dctl = rd(base + DWC3_DCTL);
        if (dctl & DWC3_DCTL_RUN_STOP) {
            wr(base + DWC3_DCTL, dctl & ~DWC3_DCTL_RUN_STOP);
            for (unsigned i = 0; i < 500; i++) {
                if (rd(base + DWC3_DSTS) & DWC3_DSTS_DEVCTRLHLT) {
                    break;
                }
                sc_delay_us(1000);
            }
        }
        wr(base + DWC3_GCTL, gctl | DWC3_GCTL_CORESOFTRESET);
        (void)rd(base + DWC3_GCTL);
        sc_delay_us(100000);
        wr(base + DWC3_GCTL, gctl & ~DWC3_GCTL_CORESOFTRESET);
    }
    unsigned usb2_ports = id == 2 ? 4u : 1u;
    unsigned usb3_ports = id == 2 ? 2u : 1u;
    for (unsigned i = 0; i < usb2_ports; i++) {
        u32 v = rd(base + DWC3_GUSB2PHYCFG(i));
        wr(base + DWC3_GUSB2PHYCFG(i),
           v & ~(DWC3_GUSB2PHYCFG_SUSPHY | DWC3_GUSB2PHYCFG_PHYSOFTRST));
    }
    for (unsigned i = 0; i < usb3_ports; i++) {
        u32 v = rd(base + DWC3_GUSB3PIPECTL(i));
        wr(base + DWC3_GUSB3PIPECTL(i),
           v & ~(DWC3_GUSB3PIPECTL_SUSPHY | DWC3_GUSB3PIPECTL_PHYSOFTRST |
                 DWC3_GUSB3PIPECTL_UX_EXIT_PX));
    }
    wr(base + DWC3_GCTL,
       (rd(base + DWC3_GCTL) & ~DWC3_GCTL_PRTCAP_MASK) |
           DWC3_GCTL_PRTCAP_HOST);
    usb_xhci_log("[usb] %s dwc3 host gctl=%08x cfg=%08x/%08x/%08x/%08x pipe=%08x/%08x\n",
                 name, rd(base + DWC3_GCTL),
                 rd(base + DWC3_GUSB2PHYCFG(0)),
                 rd(base + DWC3_GUSB2PHYCFG(1)),
                 rd(base + DWC3_GUSB2PHYCFG(2)),
                 rd(base + DWC3_GUSB2PHYCFG(3)),
                 rd(base + DWC3_GUSB3PIPECTL(0)),
                 rd(base + DWC3_GUSB3PIPECTL(1)));
}

static int xhci_init(xhci_t *h, int id, u64 phys_base) {
    (void)phys_base;
    usb_xhci_memset(h, 0, sizeof(*h));
    long mapped = rt_map_device(g_hc_base[id], 0x20000u);
    if (mapped <= 0) {
        usb_xhci_log("[usb] %d map failed %ld\n", id, mapped);
        return -1;
    }
    u64 base = (u64)(unsigned long)mapped;
    h->id = id;
    h->mmio = base;
    if (id == 2) {
        usb_hc2_soc_prepare();
    }
    usb_dwc3_host_prepare(base, id);
    u32 cap = rd(base + CAP_CAPLENGTH);
    if (((cap >> 16) & 0xffffu) < 0x90u || ((cap >> 16) & 0xffffu) == 0xffffu) {
        usb_xhci_log("[usb] %s bad cap=%08x\n", hc_name(h), cap);
        return -1;
    }
    h->caplen = cap & 0xffu;
    h->op = base + h->caplen;
    h->db = base + rd(base + CAP_DBOFF);
    h->rt = base + rd(base + CAP_RTSOFF);
    u32 hcs1 = rd(base + CAP_HCSPARAMS1);
    h->maxports = hcs1 >> 24;
    if (h->maxports > XHCI_MAX_PORTS) {
        h->maxports = XHCI_MAX_PORTS;
    }
    h->maxslots = hcs1 & 0xffu;
    if (h->maxslots > 64) {
        h->maxslots = 64;
    }
    h->csz = (rd(base + CAP_HCCPARAMS1) & (1u << 2)) ? 64 : 32;
    if (xhci_halt_reset(h) != 0) {
        return -1;
    }
    h->dcbaa = dma_alloc((h->maxslots + 1) * 8u, 64, &h->dcbaa_phys);
    h->cmd = dma_alloc(RING_BYTES, RING_BYTES, &h->cmd_phys);
    h->evt = dma_alloc(EVT_TRBS * 16u, 64, &h->evt_phys);
    u64 erst_bus = 0;
    u64 *erst = dma_alloc(16, 64, &erst_bus);
    if (!h->dcbaa || !h->cmd || !h->evt || !erst) {
        usb_xhci_log("[usb] %s ring alloc failed\n", hc_name(h));
        return -1;
    }
    erst[0] = h->evt_phys;
    erst[1] = EVT_TRBS;
    h->erst_phys = erst_bus;

    u32 ns = (((rd(base + 0x08) >> 21) & 0x1fu) << 5) |
             ((rd(base + 0x08) >> 27) & 0x1fu);
    if (ns > 32) {
        ns = 32;
    }
    if (ns > 0) {
        u32 sp_size = xhci_pick_page_size(h->op);
        u64 sp_arr_bus = 0;
        u64 *arr = dma_alloc(ns * 8u, 64, &sp_arr_bus);
        if (!arr) {
            usb_xhci_log("[usb] %s scratch arr alloc failed\n", hc_name(h));
            return -1;
        }
        h->dcbaa[0] = sp_arr_bus;
        for (u32 i = 0; i < ns; i++) {
            u64 sp_bus = 0;
            void *p = dma_alloc(sp_size, sp_size, &sp_bus);
            if (!p) {
                usb_xhci_log("[usb] %s scratch alloc failed\n", hc_name(h));
                return -1;
            }
            usb_xhci_memset(p, 0, sp_size);
            arr[i] = sp_bus;
        }
        usb_xhci_log("[usb] %s scratch=%u page=%u\n", hc_name(h), ns, sp_size);
    }
    h->cmd_enq = 0;
    h->cmd_cycle = 1;
    h->evt_deq = 0;
    h->evt_cycle = 1;

    wr(h->op + OP_CONFIG, h->maxslots);
    wr64(h->op + OP_DCBAAP, h->dcbaa_phys);
    wr64(h->op + OP_CRCR, h->cmd_phys | 1u);
    wr(h->rt + IR0_ERSTSZ, 1);
    wr64(h->rt + IR0_ERSTBA, h->erst_phys);
    wr64(h->rt + IR0_ERDP, h->evt_phys | ERDP_EHB);
    wr(h->op + OP_USBCMD, CMD_RUN);
    u32 t0 = sc_now_ms();
    u32 run_spins = 0;
    while (rd(h->op + OP_USBSTS) & STS_HALT) {
        if (sc_elapsed_ms(t0, 500u) || ++run_spins > 100000u) {
            usb_xhci_log("[usb] %s run timeout cmd=%08x sts=%08x\n",
                         hc_name(h), rd(h->op + OP_USBCMD),
                         rd(h->op + OP_USBSTS));
            return -1;
        }
        sc_delay_us(100);
    }
    for (u32 i = 1; i <= h->maxports; i++) {
        u32 sc = rd(h->op + OP_PORTSC(i));
        if (!(sc & PORT_PP)) {
            wr(h->op + OP_PORTSC(i), (sc & PORT_RW) | PORT_PP);
        }
    }
    if (id == 2) {
        for (u32 i = 1; i <= h->maxports; i++) {
            usb_xhci_log("[usb] hc2 port%u sc=%08x\n", i,
                         rd(h->op + OP_PORTSC(i)));
        }
    }
    h->present = 1;
    return 0;
}

static int port_reset(xhci_t *h, int port) {
    u32 sc = rd(h->op + OP_PORTSC(port));
    if (!(sc & PORT_CCS)) {
        return -1;
    }
    if (h->id == 2) {
        /* Power-cycle the keyboard/touchpad cover so its HID interface does
         * not inherit an old Boot Protocol state. */
        u32 base = sc & PORT_RW;
        wr(h->op + OP_PORTSC(port), base & ~PORT_PP);
        sc_delay_us(30000);
        wr(h->op + OP_PORTSC(port), base | PORT_PP);
        u32 pc_t0 = sc_now_ms();
        for (int i = 0; i < 200; i++) {
            sc_delay_us(2000);
            sc = rd(h->op + OP_PORTSC(port));
            if (sc & PORT_CCS) {
                break;
            }
            if (sc_elapsed_ms(pc_t0, 400u)) {
                break;
            }
        }
        usb_xhci_log("[usb] hc2 port%d ppcycle sc=%08x\n", port, sc);
        if (!(sc & PORT_CCS)) {
            return -1;
        }
        wr(h->op + OP_PORTSC(port),
           (sc & PORT_RW) | PORT_PRC | PORT_PEC | PORT_CSC);
        sc_delay_us(10000);
        sc = rd(h->op + OP_PORTSC(port));
    }
    if ((sc & PORT_PED) && PORT_SPEED(sc) >= 4) {
        return (int)PORT_SPEED(sc);
    }
    wr(h->op + OP_PORTSC(port), (sc & PORT_RW) | PORT_PR);
    u32 t0 = sc_now_ms();
    u32 spins = 0;
    while (!(rd(h->op + OP_PORTSC(port)) & PORT_PRC)) {
        events(h);
        if (sc_elapsed_ms(t0, 500u) || ++spins > 500u) {
            return -1;
        }
        sc_delay_us(1000);
    }
    sc = rd(h->op + OP_PORTSC(port));
    wr(h->op + OP_PORTSC(port), (sc & PORT_RW) | PORT_PRC | PORT_PEC);
    if (!(sc & PORT_CCS) || !(sc & PORT_PED)) {
        return -1;
    }
    sc_delay_us(50000);
    return (int)PORT_SPEED(sc);
}

static u8 ascii_speed(u8 sp) {
    if (sp == 1) return USB_XHCI_SPEED_FULL;
    if (sp == 2) return USB_XHCI_SPEED_LOW;
    return USB_XHCI_SPEED_HIGH;
}

/* ---- USB core types/state ------------------------------------------------ */

typedef struct {
    u8 *transfer_buffer;
    u32 transfer_length;
    u8 endpoint;
    u8 device_address;
    u8 request_type;
    u8 request;
    u16 value;
    u16 index;
    u16 length;
    int status;
    int actual_length;
} urb_t;

typedef struct {
    u8 length;
    u8 type;
    u16 bcd_usb;
    u8 device_class;
    u8 device_subclass;
    u8 device_protocol;
    u8 max_packet_size_0;
    u16 id_vendor;
    u16 id_product;
    u16 bcd_device;
    u8 manufacturer_index;
    u8 product_index;
    u8 serial_number_index;
    u8 num_configurations;
} usb_device_desc_t;

typedef struct {
    u8 length;
    u8 type;
    u16 total_length;
    u8 num_interfaces;
    u8 configuration_value;
    u8 configuration_index;
    u8 attributes;
    u8 max_power;
} usb_config_desc_t;

typedef struct {
    u8 length;
    u8 type;
    u8 num_ports;
    u16 characteristics;
    u8 power_good_delay;
    u8 max_power;
} __attribute__((packed)) usb_hub_desc_t;

#define USB_REQ_GET_STATUS 0x00
#define USB_REQ_CLEAR_FEATURE 0x01
#define USB_REQ_SET_FEATURE 0x03
#define USB_REQ_SET_ADDRESS 0x05
#define USB_REQ_GET_DESCRIPTOR 0x06
#define USB_REQ_SET_CONFIGURATION 0x09
#define USB_DESC_DEVICE 0x01
#define USB_DESC_CONFIGURATION 0x02
#define USB_DESC_INTERFACE 0x04
#define USB_DESC_ENDPOINT 0x05
#define USB_DESC_HUB 0x29

#define USB_CLASS_HID 0x03
#define USB_CLASS_MASS_STORAGE 0x08
#define USB_CLASS_HUB 0x09

#define USB_DIR_IN 0x80
#define USB_REQ_TYPE_MASK 0x60
#define USB_REQ_TYPE_STANDARD 0x00
#define USB_REQ_TYPE_CLASS 0x20
#define USB_REQ_TYPE_RECIP_DEVICE 0x00
#define USB_REQ_TYPE_RECIP_INTERFACE 0x01
#define USB_REQ_TYPE_RECIP_OTHER 0x03

/* Hub requests/features */
#define HUB_REQ_GET_DESCRIPTOR 0x06
#define HUB_REQ_GET_PORT_STATUS 0x0D
#define HUB_REQ_SET_FEATURE 0x03
#define HUB_REQ_CLEAR_FEATURE 0x01
#define HUB_FEATURE_PORT_CONNECTION 0x00
#define HUB_FEATURE_PORT_RESET 0x04
#define HUB_FEATURE_PORT_POWER 0x08
#define HUB_FEATURE_C_PORT_CONNECTION 0x10
#define HUB_FEATURE_C_PORT_RESET 0x14

#define USB_PORT_CONNECTION 0x0001u
#define USB_PORT_ENABLE 0x0002u
#define USB_PORT_LOW_SPEED 0x0200u
#define USB_PORT_HIGH_SPEED 0x0400u

/* Storage */
typedef struct {
    xhci_t *h;
    u32 probe_at;
    int failures;
    int need_reset;
    int need_port_reset;
    int transport_errors;
} usb_blk_t;
static usb_blk_t g_storage[USB_XHCI_MAX_STORAGE];
static int g_storage_count;
#define USB_BLK_CHUNK 16384u
/* SD card erase/program pauses and cheap card readers can easily exceed
 * 250 ms on a 16 KiB write; a premature timeout reset the BOT endpoints while
 * the device was still busy, wedging all later storage traffic. */
#define USB_BULK_TIMEOUT_MS 5000u
/* Media-change probes must stay short so a removed card cannot stall the USB
 * service (which also serves block.v1 requests for VFS/log writes). */
#define USB_RECOVERY_TIMEOUT_MS 1500u

static usb_xhci_device_t *usb_find_device(u8 address) {
    usb_xhci_device_t *dev = g_devices;
    while (dev) {
        if (dev->address == address && dev->used) {
            return dev;
        }
        dev = dev->next;
    }
    return 0;
}

usb_xhci_device_t *usb_xhci_find_device(u8 addr) {
    return usb_find_device(addr);
}

static void usb_alloc_device(usb_xhci_device_t *dev) {
    dev->next = g_devices;
    g_devices = dev;
}

static int usb_control_transfer(u8 addr, u8 endpoint, u8 request_type,
                                u8 request, u16 value, u16 index, void *data,
                                u16 len, u32 timeout);

static int usb_set_address(usb_xhci_device_t *dev, u8 address) {
    int ret = usb_control_transfer(0, 0,
                                   USB_DIR_IN == 0 ? 0 : 0x00,
                                   USB_REQ_SET_ADDRESS, address, 0, 0, 0, 100);
    if (ret == 0) {
        dev->address = address;
        sc_delay_us(2000);
    }
    return ret;
}

static int usb_get_device_descriptor(usb_xhci_device_t *dev,
                                     usb_device_desc_t *desc) {
    usb_device_desc_t tmp;
    int ret = usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_DEVICE,
        USB_REQ_GET_DESCRIPTOR, (USB_DESC_DEVICE << 8) | 0, 0, &tmp, 8, 1000);
    if (ret < 0) {
        return ret;
    }
    if (tmp.max_packet_size_0 != 0) {
        dev->ep0_mps = tmp.max_packet_size_0;
    } else if (dev->ep0_mps == 0) {
        dev->ep0_mps = dev->speed == USB_XHCI_SPEED_HIGH ? 64 : 8;
    }
    return usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_DEVICE,
        USB_REQ_GET_DESCRIPTOR, (USB_DESC_DEVICE << 8) | 0, 0, desc,
        sizeof(*desc), 1000);
}

static int usb_get_config_descriptor(usb_xhci_device_t *dev,
                                     usb_config_desc_t *desc) {
    return usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_DEVICE,
        USB_REQ_GET_DESCRIPTOR, (USB_DESC_CONFIGURATION << 8) | 0, 0, desc,
        sizeof(*desc), 1000);
}

static int usb_set_configuration(usb_xhci_device_t *dev, u8 config) {
    return usb_control_transfer(
        dev->address, 0,
        USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_DEVICE,
        USB_REQ_SET_CONFIGURATION, config, 0, 0, 0, 1000);
}

static int usb_parse_configuration(usb_xhci_device_t *dev, u8 *buffer,
                                   u16 length) {
    u8 *p = buffer;
    u8 *end = buffer + length;
    if (p + sizeof(usb_config_desc_t) > end) {
        return -1;
    }
    usb_config_desc_t *config = (usb_config_desc_t *)p;
    p += config->length;
    dev->num_endpoints = 0;
    dev->num_interfaces = 0;
    u8 cur_intf = 0xff;
    while (p + 2 <= end) {
        u8 dl = p[0];
        u8 dt = p[1];
        if (dl == 0 || p + dl > end) {
            break;
        }
        if (dt == USB_DESC_INTERFACE && dl >= 9) {
            if (dev->num_interfaces < USB_XHCI_MAX_INTERFACES) {
                cur_intf = dev->num_interfaces++;
                dev->intf[cur_intf].number = p[2];
                dev->intf[cur_intf].interface_class = p[5];
                dev->intf[cur_intf].interface_subclass = p[6];
                dev->intf[cur_intf].interface_protocol = p[7];
                dev->intf[cur_intf].ep_in = 0;
                dev->intf[cur_intf].ep_in_mps = 0;
            } else {
                cur_intf = 0xff;
            }
            int boot_intf = (p[5] == USB_CLASS_HID && p[6] == 1 &&
                             (p[7] == 1 || p[7] == 2));
            int boot_locked = (dev->class == USB_CLASS_HID &&
                               dev->subclass == 1 &&
                               (dev->protocol == 1 || dev->protocol == 2));
            if (boot_intf) {
                dev->class = p[5];
                dev->subclass = p[6];
                dev->protocol = p[7];
            } else if (!boot_locked) {
                dev->class = p[5];
                dev->subclass = p[6];
                dev->protocol = p[7];
            }
        } else if (dt == USB_DESC_ENDPOINT && dl >= 7) {
            if (dev->num_endpoints < USB_XHCI_MAX_ENDPOINTS) {
                u8 idx = dev->num_endpoints++;
                usb_xhci_endpoint_t *e = &dev->ep[idx];
                u8 *q = p;
                e->length = q[0];
                e->type = q[1];
                e->address = q[2];
                e->attributes = q[3];
                e->max_packet_size = (u16)(q[4] | ((u16)q[5] << 8));
                e->interval = q[6];
                e->refresh = 0;
                e->synch_address = 0;
                if (cur_intf != 0xff &&
                    (e->attributes & 0x03) == USB_XHCI_EP_INTERRUPT &&
                    (e->address & 0x80)) {
                    dev->intf[cur_intf].ep_in = e->address;
                    dev->intf[cur_intf].ep_in_mps = e->max_packet_size;
                }
            }
        }
        p += dl;
    }
    return 0;
}

/* ---- HID state ----------------------------------------------------------- */

typedef struct {
    u8 valid;
    u8 report_id;
    u8 report_bytes;
    i16 button_bit;
    i16 x_bit;
    i16 y_bit;
    i16 wheel_bit;
    u8 button_count;
    u8 x_size;
    u8 y_size;
    u8 wheel_size;
} hid_mouse_layout_t;

typedef struct {
    u8 keyboard;
    u8 keyboard_id;
    u8 touchpad_id;
    u8 touchpad_fingers;
    hid_mouse_layout_t mouse;
} hid_parsed_report_t;

typedef struct {
    u8 used;
    u8 kind; /* bit0 keyboard, bit1 mouse (may be combined) */
    usb_xhci_device_t *dev;
    u8 interface;
    u8 endpoint_in;
    u16 max_packet;
    u8 subclass;
    u8 protocol;
    u8 report_id;
    u8 no_ctrl;
    u8 has_keyboard;
    u8 kbd_report_id;
    u8 fallback_mouse;
    u8 raw_logs;
    u8 ctrl_logs;
    u32 ctrl_next_ms;
    u8 prev_mods;
    u8 prev_keys[6];
    u8 prev_buttons;
    u8 ptp_report_id;
    u8 ptp_fingers;
    u8 ptp_have;
    u8 ptp_finger;
    u8 ptp_contact;
    u8 ptp_logs;
    u8 ptp_move_logs;
    u8 ptp_ctrl_logs;
    u8 ptp_ctrl_errs;
    u8 mouse_logs;
    u8 kbd_raw_logs;
    u8 proto_retries;
    u8 proto_target;
    u32 proto_next_ms;
    u32 ptp_ctrl_next_ms;
    u16 ptp_last_x;
    u16 ptp_last_y;
    u32 ptp_last_ms;
    u8 ptp_stream[128];
    u8 ptp_stream_len;
    u32 ptp_stream_ms;
    u8 ptp_tap_active;
    u8 ptp_tap_btn;
    u8 ptp_tap_finger;
    u8 ptp_tap_contact;
    u16 ptp_tap_x;
    u16 ptp_tap_y;
    u32 ptp_tap_start_ms;
    u8 ptp_drag_active;
    u16 ptp_drag_x;
    u16 ptp_drag_y;
    i64 ptp_rem_x;
    i64 ptp_rem_y;
    hid_mouse_layout_t layout;
    u8 report_buf[64];
} hid_dev_t;

static hid_dev_t g_hids[4];
static int g_keyboard_ready;
static int g_mouse_ready;
static unsigned long g_hid_polls;
static unsigned long g_mouse_reports;
static unsigned long g_mouse_events;
static unsigned long g_keyboard_reports;
static unsigned long g_int_recovers;
static oa_input_emit_fn g_hid_emit;
static void *g_hid_emit_ctx;

void usb_xhci_hid_set_event_sink(oa_input_emit_fn sink, void *ctx) {
    g_hid_emit = sink;
    g_hid_emit_ctx = ctx;
}

static void hid_emit(const oa_input_event_t *ev) {
    if (!g_hid_emit || !ev) {
        return;
    }
    if (ev->type == OA_INPUT_EVENT_MOUSE) {
        g_mouse_events++;
    }
    g_hid_emit(ev, g_hid_emit_ctx);
}

int usb_xhci_hid_keyboard_ready(void) {
    return g_keyboard_ready;
}

int usb_xhci_hid_mouse_ready(void) {
    return g_mouse_ready;
}

void usb_xhci_hid_get_stats(unsigned long *polls, unsigned long *mouse_reports,
                            unsigned long *mouse_events,
                            unsigned long *keyboard_reports,
                            unsigned long *int_recovers) {
    if (polls) {
        *polls = g_hid_polls;
    }
    if (mouse_reports) {
        *mouse_reports = g_mouse_reports;
    }
    if (mouse_events) {
        *mouse_events = g_mouse_events;
    }
    if (keyboard_reports) {
        *keyboard_reports = g_keyboard_reports;
    }
    if (int_recovers) {
        *int_recovers = g_int_recovers;
    }
}

static int key_in_list(const u8 *keys, u8 key) {
    for (int i = 0; i < 6; i++) {
        if (keys[i] == key) {
            return 1;
        }
    }
    return 0;
}

static u16 hid_usage_to_code(u8 usage, u8 mods) {
    u8 shift = (mods & 0x22u) != 0;
    if (usage >= 0x04 && usage <= 0x1D) {
        char ch = (char)('a' + (usage - 0x04));
        if (shift) {
            ch = (char)(ch - 'a' + 'A');
        }
        return (u16)ch;
    }
    if (usage >= 0x1E && usage <= 0x26) {
        static const char digits[] = "123456789";
        return (u16)(shift ? "!@#$%^&*("[usage - 0x1E]
                           : (char)digits[usage - 0x1E]);
    }
    if (usage == 0x27) {
        return (u16)(shift ? ')' : '0');
    }
    switch (usage) {
        case 0x28: return (u16)'\n';
        case 0x29: return 0x1B;
        case 0x2A: return (u16)'\b';
        case 0x2B: return (u16)'\t';
        case 0x2C: return (u16)' ';
        case 0x2D: return (u16)(shift ? '_' : '-');
        case 0x2E: return (u16)(shift ? '+' : '=');
        case 0x2F: return (u16)(shift ? '{' : '[');
        case 0x30: return (u16)(shift ? '}' : ']');
        case 0x31: return (u16)(shift ? '|' : '\\');
        case 0x33: return (u16)(shift ? ':' : ';');
        case 0x34: return (u16)(shift ? '"' : '\'');
        case 0x35: return (u16)(shift ? '~' : '`');
        case 0x36: return (u16)(shift ? '<' : ',');
        case 0x37: return (u16)(shift ? '>' : '.');
        case 0x38: return (u16)(shift ? '?' : '/');
        case 0x4F: return 0x4D;
        case 0x50: return 0x4B;
        case 0x51: return 0x50;
        case 0x52: return 0x48;
        case 0x49: return 0x52;
        case 0x4A: return 0x47;
        case 0x4B: return 0x49;
        case 0x4C: return 0x53;
        case 0x4D: return 0x4F;
        case 0x4E: return 0x51;
        default: return (u16)usage;
    }
}

static void push_key(u16 code, u8 pressed) {
    if (code == 0) {
        return;
    }
    static int g_key_logs;
    if (g_key_logs < 12) {
        g_key_logs++;
        usb_xhci_log("[usb] key code=%u down=%u\n", (unsigned)code,
                     (unsigned)(pressed ? 1 : 0));
    }
    oa_input_event_t ev;
    usb_xhci_memset(&ev, 0, sizeof(ev));
    ev.type = OA_INPUT_EVENT_KEY;
    ev.code = code;
    ev.value = pressed ? 1 : 0;
    hid_emit(&ev);
}

static void keyboard_report(hid_dev_t *hd, const u8 *data, u32 len) {
    if (!hd || !data || len < 3) {
        return;
    }
    u8 mods = data[0];
    u8 keys[6] = {0, 0, 0, 0, 0, 0};
    for (u32 i = 0; i < 6 && 2 + i < len; i++) {
        keys[i] = data[2 + i];
    }
    static const u16 mod_codes[8] = {
        0x11, 0x10, 0x12, 0x14, 0x11, 0x10, 0x12, 0x14,
    };
    for (int i = 0; i < 8; i++) {
        int was = (hd->prev_mods >> i) & 1;
        int now = (mods >> i) & 1;
        if (was != now) {
            push_key(mod_codes[i], (u8)now);
        }
    }
    for (int i = 0; i < 6; i++) {
        u8 old = hd->prev_keys[i];
        if (old && !key_in_list(keys, old)) {
            push_key(hid_usage_to_code(old, mods), 0);
        }
    }
    for (int i = 0; i < 6; i++) {
        u8 nw = keys[i];
        if (nw && !key_in_list(hd->prev_keys, nw)) {
            push_key(hid_usage_to_code(nw, mods), 1);
        }
    }
    hd->prev_mods = mods;
    usb_xhci_memcpy(hd->prev_keys, keys, sizeof(keys));
}

static u32 hid_field_u32(const u8 *data, int bit, int width) {
    u32 value = 0;
    for (int i = 0; i < width && width <= 32; i++) {
        if (data[(bit + i) / 8] & (1u << ((bit + i) % 8))) {
            value |= 1u << i;
        }
    }
    return value;
}

static i32 hid_field_signed(const u8 *data, int bit, int width) {
    u32 value = hid_field_u32(data, bit, width);
    if (width > 0 && width < 32 && (value & (1u << (width - 1)))) {
        value |= ~((1u << width) - 1u);
    }
    return (i32)value;
}

/* Parse the HID report descriptor for report IDs and mouse button/X/Y/wheel
 * bit fields (similar to the Q8B/Radxa hid_report subset).  Boot-subclass
 * composite touchpads often require report protocol once report IDs or
 * multiple collections are present. */
static void hid_parse_report_full(const u8 *data, u32 length, u16 packet_size,
                                  hid_parsed_report_t *out) {
    u32 bits[256];
    u32 usages[16];
    if (!data || !out) {
        return;
    }
    usb_xhci_memset(out, 0, sizeof(*out));
    usb_xhci_memset(bits, 0, sizeof(bits));
    usb_xhci_memset(usages, 0, sizeof(usages));
    u32 page = 0, count = 0, size = 0, minimum = 0, maximum = 0;
    u32 usage_count = 0;
    u8 id = 0, have_range = 0;
    int depth = 0, mouse_depth = -1, keyboard_depth = -1, chosen_id = -1;
    int touchpad_depth = -1;
    hid_mouse_layout_t *mouse = &out->mouse;
    mouse->button_bit = -1;
    mouse->x_bit = -1;
    mouse->y_bit = -1;
    mouse->wheel_bit = -1;
    for (u32 off = 0; off < length;) {
        u8 prefix = data[off++];
        u32 value = 0;
        if (prefix == 0xfe) {
            if (off + 2u > length || off + 2u + data[off] > length) {
                break;
            }
            off += 2u + data[off];
            continue;
        }
        u32 width = (prefix & 3u) == 3u ? 4u : (u32)(prefix & 3u);
        u32 type = (prefix >> 2) & 3u;
        u32 tag = prefix >> 4;
        if (off + width > length) {
            break;
        }
        for (u32 i = 0; i < width; i++) {
            value |= (u32)data[off + i] << (8u * i);
        }
        off += width;
        if (type == 1u) {
            if (tag == 0u) {
                page = value;
            } else if (tag == 7u) {
                size = value;
            } else if (tag == 9u) {
                count = value;
            } else if (tag == 8u) {
                id = (u8)value;
                if (id && bits[id] == 0) {
                    bits[id] = 8;
                }
                if (touchpad_depth >= 0 && out->touchpad_id == 0) {
                    out->touchpad_id = id;
                }
            }
            continue;
        }
        if (type == 2u) {
            if (tag == 0u && usage_count < 16u) {
                usages[usage_count++] = value;
            } else if (tag == 1u) {
                minimum = value;
                have_range = 1;
            } else if (tag == 2u) {
                maximum = value;
            }
            continue;
        }
        if (type != 0u) {
            continue;
        }
        if (tag == 10u) { /* Collection(Application) */
            u32 usage = usage_count ? usages[0] : minimum;
            depth++;
            if (value == 1u && page == 1u) {
                if (usage == 2u || usage == 1u) {
                    mouse_depth = depth;
                } else if (usage == 6u) {
                    keyboard_depth = depth;
                }
            } else if (value == 1u && page == 0x0du &&
                       usage == 0x05u) { /* Digitizer / Touch Pad */
                touchpad_depth = depth;
            } else if (value == 2u && page == 0x0du &&
                       usage == 0x22u && touchpad_depth >= 0 &&
                       depth == touchpad_depth + 1) { /* Finger */
                if (out->touchpad_fingers < 16u) {
                    out->touchpad_fingers++;
                }
            }
        } else if (tag == 12u) { /* End Collection */
            if (depth == mouse_depth) {
                mouse_depth = -1;
            }
            if (depth == keyboard_depth) {
                keyboard_depth = -1;
            }
            if (depth == touchpad_depth) {
                touchpad_depth = -1;
            }
            if (depth > 0) {
                depth--;
            }
        } else if (tag == 8u) { /* Input */
            if (keyboard_depth >= 0 && !out->keyboard) {
                out->keyboard = 1;
                out->keyboard_id = id;
            }
            if (mouse_depth >= 0 && !(value & 1u) && (value & 2u) &&
                size && size <= 16u && count <= 32u &&
                (chosen_id < 0 || chosen_id == id)) {
                for (u32 i = 0; i < count; i++) {
                    u32 usage = usage_count
                                    ? usages[i < usage_count ? i
                                                             : usage_count - 1u]
                                : (have_range && minimum + i <= maximum
                                       ? minimum + i
                                       : maximum);
                    u32 bit = bits[id] + i * size;
                    if (page == 9u && usage == 1u &&
                        mouse->button_bit < 0) {
                        mouse->button_bit = (i16)bit;
                        mouse->button_count = (u8)(count > 8u ? 8u : count);
                        chosen_id = (int)id;
                    } else if (page == 1u && (value & 4u) &&
                               usage == 0x30u && mouse->x_bit < 0) {
                        mouse->x_bit = (i16)bit;
                        mouse->x_size = (u8)size;
                        chosen_id = (int)id;
                    } else if (page == 1u && (value & 4u) &&
                               usage == 0x31u && mouse->y_bit < 0) {
                        mouse->y_bit = (i16)bit;
                        mouse->y_size = (u8)size;
                        chosen_id = (int)id;
                    } else if (page == 1u && (value & 4u) &&
                               usage == 0x38u && mouse->wheel_bit < 0) {
                        mouse->wheel_bit = (i16)bit;
                        mouse->wheel_size = (u8)size;
                    }
                }
            }
            if (size && count <= 256u && size * count <= 4096u &&
                bits[id] <= 4096u - size * count) {
                bits[id] += size * count;
            }
        }
        usage_count = 0;
        have_range = 0;
    }
    if (chosen_id < 0 || mouse->button_bit < 0 || mouse->x_bit < 0 ||
        mouse->y_bit < 0 || mouse->x_size == 0 || mouse->y_size == 0 ||
        mouse->button_count == 0) {
        return;
    }
    u32 bytes = (bits[chosen_id] + 7u) / 8u;
    if (bytes == 0 || bytes > 64u || bytes > packet_size ||
        (u32)mouse->button_bit + mouse->button_count > bytes * 8u ||
        mouse->x_bit + mouse->x_size > (int)(bytes * 8u) ||
        mouse->y_bit + mouse->y_size > (int)(bytes * 8u) ||
        (mouse->wheel_bit >= 0 &&
         mouse->wheel_bit + mouse->wheel_size > (int)(bytes * 8u))) {
        return;
    }
    mouse->valid = 1;
    mouse->report_id = (u8)chosen_id;
    mouse->report_bytes = (u8)bytes;
}

static int hid_decode_mouse(const hid_mouse_layout_t *layout,
                            const u8 *report, u32 length, i32 *dx, i32 *dy,
                            i32 *wheel, u8 *buttons) {
    if (!layout || !layout->valid || !report ||
        length < layout->report_bytes ||
        (layout->report_id && report[0] != layout->report_id)) {
        return 0;
    }
    *dx = hid_field_signed(report, layout->x_bit, layout->x_size);
    *dy = hid_field_signed(report, layout->y_bit, layout->y_size);
    u8 btn = 0;
    u32 nbtn = layout->button_count;
    if (nbtn > 3u) {
        nbtn = 3u;
    }
    for (u32 i = 0; i < nbtn; i++) {
        if (hid_field_u32(report, layout->button_bit + (int)i, 1) & 1u) {
            btn |= (u8)(1u << i);
        }
    }
    *buttons = btn;
    *wheel = layout->wheel_bit >= 0
                 ? hid_field_signed(report, layout->wheel_bit,
                                    layout->wheel_size)
                 : 0;
    return 1;
}

static void mouse_report(hid_dev_t *hd, const u8 *data, u32 len) {
    if (!hd || !data) {
        return;
    }
    i32 dx = 0, dy = 0, wheel = 0;
    u8 buttons = 0;
    if (hd->layout.valid) {
        if (!hid_decode_mouse(&hd->layout, data, len, &dx, &dy, &wheel,
                              &buttons)) {
            return;
        }
    } else {
        if (len < 3) {
            return;
        }
        if (hd->report_id != 0) {
            if (data[0] != hd->report_id || len < 4) {
                return;
            }
            data++;
            len--;
        }
        buttons = data[0];
        dx = (i8)data[1];
        dy = (i8)data[2];
        wheel = len > 3 ? (i8)data[3] : 0;
    }
    if (buttons == 0 && hd->prev_buttons == 0 && dx == 0 && dy == 0 &&
        wheel == 0) {
        return;
    }
    if (hd->mouse_logs < 8) {
        hd->mouse_logs++;
        usb_xhci_log("[usb] mouse if=%u rid=%u btn=%02x dx=%d dy=%d w=%d\n",
                     hd->interface, hd->layout.report_id, (unsigned)buttons,
                     (int)dx, (int)dy, (int)wheel);
    }
    hd->prev_buttons = buttons;
    oa_input_event_t ev;
    usb_xhci_memset(&ev, 0, sizeof(ev));
    ev.type = OA_INPUT_EVENT_MOUSE;
    ev.value = buttons;
    ev.x = dx;
    ev.y = dy;
    ev.wheel = wheel;
    hid_emit(&ev);
}

int usb_xhci_parse_report_descriptor(const u8 *desc, u32 len,
                                   usb_xhci_hid_report_info_t *out) {
    if (!desc || !out) {
        return -1;
    }
    usb_xhci_memset(out, 0, sizeof(*out));
    u32 pos = 0;
    u8 usage_page = 0;
    u8 first_usage_page = 0;
    u8 usage = 0;
    u8 report_id = 0;
    u16 report_size = 0;
    while (pos < len) {
        u8 prefix = desc[pos];
        if (prefix == 0) {
            break;
        }
        u8 size = prefix & 3u;
        u8 type = (prefix >> 2) & 3u;
        u8 tag = (prefix >> 4) & 0x0fu;
        u32 value = 0;
        for (u8 i = 0; i < size && pos + 1 + i < len; i++) {
            value |= (u32)desc[pos + 1 + i] << (8 * i);
        }
        if (type == 1) {
            if (tag == 0) {
                usage_page = (u8)value;
            } else if (tag == 7) {
                report_size = (u16)value;
            } else if (tag == 8 && report_id == 0) {
                report_id = (u8)value;
            }
        } else if (type == 2 && tag == 0 && usage == 0) {
            usage = (u8)value;
            first_usage_page = usage_page;
        }
        pos += 1u + size;
    }
    out->report_id = report_id;
    out->report_size = report_size;
    out->usage_page = first_usage_page;
    out->usage = usage;
    return 0;
}

int usb_xhci_get_report_descriptor(usb_xhci_device_t *dev, u8 interface,
                                 u8 *buf, u16 len) {
    if (!dev || !buf) {
        return -1;
    }
    return usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_INTERFACE,
        USB_REQ_GET_DESCRIPTOR, (0x22u << 8) | 0, interface, buf, len, 1000);
}

int usb_xhci_hid_set_idle(usb_xhci_device_t *dev, u8 interface, u8 duration) {
    return usb_control_transfer(
        dev->address, 0, USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE,
        0x0A, (u16)((duration << 8) | 0), interface, 0, 0, 1000);
}

int usb_xhci_hid_set_protocol(usb_xhci_device_t *dev, u8 interface, u8 protocol) {
    return usb_control_transfer(
        dev->address, 0, USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE,
        0x0B, protocol, interface, 0, 0, 1000);
}

static int usb_xhci_hid_get_protocol(usb_xhci_device_t *dev, u8 interface,
                                     u8 *out) {
    u8 val = 0xff;
    int rc = usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE, 0x03,
        0, interface, &val, 1, 1000);
    if (rc >= 0 && out) {
        *out = val;
    }
    return rc;
}

static int usb_xhci_hid_set_feature(usb_xhci_device_t *dev, u8 interface,
                                    u8 report_id, const u8 *payload,
                                    u16 payload_len) {
    u8 buf[64];
    if (!payload || payload_len + 1u > sizeof(buf)) {
        return -1;
    }
    buf[0] = report_id;
    usb_xhci_memcpy(buf + 1u, payload, payload_len);
    return usb_control_transfer(
        dev->address, 0, USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE,
        0x09, (u16)((3u << 8) | report_id), interface, buf,
        (u16)(payload_len + 1u), 1000);
}

static int usb_xhci_hid_get_feature(usb_xhci_device_t *dev, u8 interface,
                                    u8 report_id, u8 *buf, u16 len) {
    return usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE, 0x01,
        (u16)((3u << 8) | report_id), interface, buf, len, 1000);
}

static void hid_log_hex(const char *tag, u8 iface, const u8 *buf, u32 len) {
    static const char hx[] = "0123456789abcdef";
    for (u32 off = 0; off < len && off < 1024u; off += 48u) {
        char hex[200];
        int pos = 0;
        u32 show = len - off;
        if (show > 48u) {
            show = 48u;
        }
        for (u32 i = 0; i < show && pos + 3 < (int)sizeof(hex); i++) {
            u8 b = buf[off + i];
            hex[pos++] = hx[(b >> 4) & 15u];
            hex[pos++] = hx[b & 15u];
            if ((i & 7u) == 7u && i + 1u < show) {
                hex[pos++] = ' ';
            }
        }
        hex[pos] = 0;
        usb_xhci_log("[usb] %s if=%u off=%u: %s\n", tag, iface, off, hex);
    }
}

void usb_xhci_hid_attach(const usb_xhci_hid_interface_t *info) {
    if (!info || !info->dev || info->ep_in == 0) {
        return;
    }
    int boot_kbd = (info->subclass == 1 && info->protocol == 1);
    int boot_mouse = (info->subclass == 1 && info->protocol == 2);
    u8 kind = 0;
    u8 ep_interval = 0;
    for (int j = 0; j < info->dev->num_endpoints; j++) {
        if (info->dev->ep[j].address == info->ep_in) {
            ep_interval = info->dev->ep[j].interval;
            break;
        }
    }
    hid_parsed_report_t parsed;
    usb_xhci_memset(&parsed, 0, sizeof(parsed));
    u32 desc_len = 0;
    u8 *desc = (u8 *)usb_xhci_alloc(1024);
    int got = -1;
    if (desc) {
        usb_xhci_memset(desc, 0, 1024);
        got = usb_xhci_get_report_descriptor(info->dev, info->interface, desc,
                                             1024);
        if (got > 0) {
            desc_len = (u32)got;
            hid_parse_report_full(desc, desc_len, info->ep_in_mps, &parsed);
        }
    }
    if (info->dev->vendor == 0x12d1 && info->dev->product == 0x10b8 &&
        desc && desc_len > 0) {
        hid_log_hex("hiddesc", info->interface, desc, desc_len);
    }
    if (boot_kbd) {
        kind = parsed.mouse.valid ? 3u : 1u;
    } else if (boot_mouse || parsed.mouse.valid) {
        if (boot_mouse && !parsed.mouse.valid) {
            kind = 2;
        } else {
            kind |= 2;
            if (!boot_mouse && parsed.keyboard) {
                kind |= 1;
            }
        }
    } else if (parsed.keyboard) {
        kind = 1;
    }
    usb_xhci_log("[usb] hid if=%u sub=%u proto=%u ep=%02x mps=%u bi=%u "
                 "desc=%d kbd=%u kid=%u mouse=%u mid=%u mb=%u btn=%d "
                 "x=%d/%u y=%d/%u w=%d/%u kind=%u\n",
                 info->interface, info->subclass, info->protocol, info->ep_in,
                 info->ep_in_mps, ep_interval, got, parsed.keyboard,
                 parsed.keyboard_id, parsed.mouse.valid,
                 parsed.mouse.report_id, parsed.mouse.report_bytes,
                 parsed.mouse.button_bit, parsed.mouse.x_bit,
                 parsed.mouse.x_size, parsed.mouse.y_bit, parsed.mouse.y_size,
                 parsed.mouse.wheel_bit, parsed.mouse.wheel_size, kind);
    if (kind == 0) {
        return;
    }
    hid_dev_t *slot = 0;
    for (int i = 0; i < 4; i++) {
        if (!g_hids[i].used) {
            slot = &g_hids[i];
            break;
        }
    }
    if (!slot) {
        return;
    }
    usb_xhci_memset(slot, 0, sizeof(*slot));
    slot->used = 1;
    slot->kind = kind;
    slot->has_keyboard = (kind & 1) ? 1 : 0;
    slot->dev = info->dev;
    slot->interface = info->interface;
    slot->endpoint_in = info->ep_in;
    slot->max_packet = info->ep_in_mps ? info->ep_in_mps : 8;
    if (slot->max_packet > sizeof(slot->report_buf)) {
        slot->max_packet = sizeof(slot->report_buf);
    }
    slot->subclass = info->subclass;
    slot->protocol = info->protocol;
    slot->ptp_report_id = parsed.touchpad_id;
    slot->ptp_fingers = parsed.touchpad_fingers;
    u8 mode = 1;
    u8 idle = 0;
    int is_cover = (info->dev->vendor == 0x12d1 &&
                    info->dev->product == 0x10b8);
    if (boot_kbd && parsed.mouse.valid) {
        /* The keyboard interface also exposes a Mouse collection (report
         * ID 12): keep report protocol and decode both IDs on ep81. */
        slot->kbd_report_id = parsed.keyboard_id
                                  ? parsed.keyboard_id
                                  : 2u;
        slot->layout = parsed.mouse;
        slot->report_id = parsed.mouse.report_id;
        mode = 1;
        idle = 0;
    } else if (boot_kbd) {
        slot->kbd_report_id = 0;
        slot->layout.valid = 0;
        slot->report_id = 0;
        mode = 0;
        idle = 10;
    } else if (boot_mouse && parsed.mouse.valid) {
        /* Composite touchpad reports need Report Protocol + report ID 4;
         * boot protocol left ep=83 completely silent. */
        slot->kbd_report_id = 0;
        slot->layout = parsed.mouse;
        slot->fallback_mouse = 0;
        slot->report_id = parsed.mouse.report_id;
        mode = 1;
        idle = 0;
    } else if (boot_mouse) {
        slot->kbd_report_id = 0;
        slot->layout.valid = 0;
        slot->fallback_mouse = 1;
        slot->report_id = 0;
        mode = 0;
        idle = 10;
    } else {
        slot->kbd_report_id = parsed.keyboard ? parsed.keyboard_id : 0;
        slot->layout = parsed.mouse;
        slot->report_id = parsed.mouse.valid ? parsed.mouse.report_id
                                             : slot->kbd_report_id;
        mode = 1;
        idle = 0;
    }
    if (is_cover) {
        /* Linux uses HID_QUIRK_NO_INIT_REPORTS for this cover. */
        slot->no_ctrl = 1;
    }
    int proto_rc = 0;
    int idle_rc = 0;
    if (info->subclass == 1) {
        u8 pre = 0xff;
        int pre_get =
            usb_xhci_hid_get_protocol(info->dev, info->interface, &pre);
        if (is_cover) {
            usb_xhci_log("[usb] hid proto before if=%u want=%u get=%d val=%u\n",
                         info->interface, mode, pre_get, pre);
        }
        if (is_cover && info->interface == 2 && pre != 1) {
            int c0 = usb_set_configuration(info->dev, 0);
            int c1 = usb_set_configuration(info->dev, 1);
            pre_get =
                usb_xhci_hid_get_protocol(info->dev, info->interface, &pre);
            usb_xhci_log("[usb] hid cfgreset if=2 c0=%d c1=%d get=%d val=%u\n",
                         c0, c1, pre_get, pre);
            if (pre != 1) {
                int si = usb_control_transfer(
                    info->dev->address, 0,
                    USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_INTERFACE, 0x0B,
                    0, info->interface, 0, 0, 1000);
                pre_get = usb_xhci_hid_get_protocol(info->dev,
                                                    info->interface, &pre);
                usb_xhci_log("[usb] hid setiface if=2 rc=%d get=%d val=%u\n",
                             si, pre_get, pre);
            }
        }
        if (is_cover && info->interface == 2) {
            u8 input_mode = 3;
            int im_rc = usb_xhci_hid_set_feature(info->dev, 2, 10, &input_mode,
                                                 1);
            u8 switches = 3;
            int sw_rc = usb_xhci_hid_set_feature(info->dev, 2, 11, &switches,
                                                 1);
            u8 fbuf[8];
            usb_xhci_memset(fbuf, 0, sizeof(fbuf));
            int fg_rc = usb_xhci_hid_get_feature(info->dev, 2, 10, fbuf, 2);
            usb_xhci_log("[usb] hid feature if=2 im=%d sw=%d get=%d "
                         "data=%02x %02x\n",
                         im_rc, sw_rc, fg_rc, fbuf[0], fbuf[1]);
            pre_get =
                usb_xhci_hid_get_protocol(info->dev, info->interface, &pre);
            usb_xhci_log("[usb] hid proto afterfeat if=%u get=%d val=%u\n",
                         info->interface, pre_get, pre);
        }
        if (!is_cover || pre != mode) {
            proto_rc =
                usb_xhci_hid_set_protocol(info->dev, info->interface, mode);
        }
        idle_rc = usb_xhci_hid_set_idle(info->dev, info->interface, idle);
        if (proto_rc < 0 || idle_rc < 0) {
            usb_xhci_log("[usb] hid setup failed if=%u proto=%d idle=%d\n",
                         info->interface, proto_rc, idle_rc);
        }
        u8 proto_now = 0xff;
        int proto_get =
            usb_xhci_hid_get_protocol(info->dev, info->interface, &proto_now);
        if (is_cover) {
            usb_xhci_log("[usb] hid proto if=%u want=%u set=%d get=%d "
                         "val=%u idle=%d\n",
                         info->interface, mode, proto_rc, proto_get, proto_now,
                         idle_rc);
        }

        if (is_cover && mode == 1 && proto_now != 1) {
            sc_delay_us(5000);
            int sw_rc = usb_control_transfer(
                info->dev->address, 0,
                USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_INTERFACE, 0x0B,
                0x0100, info->interface, 0, 0, 1000);
            proto_get = usb_xhci_hid_get_protocol(info->dev, info->interface,
                                                  &proto_now);
            usb_xhci_log("[usb] hid proto swap if=%u set=%d get=%d val=%u\n",
                         info->interface, sw_rc, proto_get, proto_now);
            if (proto_now != 1) {
                int z_rc = usb_xhci_hid_set_protocol(info->dev,
                                                     info->interface, 0);
                int gz = usb_xhci_hid_get_protocol(
                    info->dev, info->interface, &proto_now);
                usb_xhci_log("[usb] hid proto zero if=%u set=%d get=%d val=%u\n",
                             info->interface, z_rc, gz, proto_now);
                proto_rc = usb_xhci_hid_set_protocol(info->dev,
                                                     info->interface, 1);
                proto_get = usb_xhci_hid_get_protocol(
                    info->dev, info->interface, &proto_now);
                usb_xhci_log("[usb] hid proto restore if=%u set=%d get=%d "
                             "val=%u\n",
                             info->interface, proto_rc, proto_get, proto_now);
            }
            if (proto_now != 1) {
                slot->proto_target = 1;
                slot->proto_next_ms = (u32)oa_clock_ms() + 50u;
            }
        }
    }
    if (kind & 1) {
        g_keyboard_ready = 1;
        usb_xhci_log("[usb] keyboard ready if=%u ep=%02x kbdid=%u\n",
                     info->interface, info->ep_in, slot->kbd_report_id);
    }
    if (kind & 2) {
        g_mouse_ready = 1;
        usb_xhci_log("[usb] mouse/touchpad ready if=%u ep=%02x rid=%u "
                     "mode=%u layout=%u proto=%d idle=%d\n",
                     info->interface, info->ep_in, parsed.mouse.report_id,
                     mode, parsed.mouse.valid, proto_rc, idle_rc);
    }
    if (slot->ptp_report_id) {
        usb_xhci_log("[usb] ptp ready if=%u ep=%02x rid=%u fingers=%u\n",
                     info->interface, info->ep_in, slot->ptp_report_id,
                     slot->ptp_fingers);
    }
}

static void ptp_tap_finish(hid_dev_t *hd, u32 now) {
    if (!hd || !hd->ptp_tap_active) {
        return;
    }
    u32 dur = now - hd->ptp_tap_start_ms;
    int ok = !hd->ptp_tap_btn && dur <= 220u &&
             !(hd->prev_buttons & 1u);
    hd->ptp_tap_active = 0;
    if (!ok) {
        return;
    }
    static int tap_logs;
    if (tap_logs < 16) {
        tap_logs++;
        usb_xhci_log("[usb] ptp tap if=%u dur=%u\n", hd->interface,
                     (unsigned)dur);
    }
    oa_input_event_t ev;
    usb_xhci_memset(&ev, 0, sizeof(ev));
    ev.type = OA_INPUT_EVENT_MOUSE;
    ev.value = (int)(hd->prev_buttons | 1u);
    hid_emit(&ev);
    usb_xhci_memset(&ev, 0, sizeof(ev));
    ev.type = OA_INPUT_EVENT_MOUSE;
    ev.value = (int)(hd->prev_buttons & ~1u);
    hid_emit(&ev);
}

static void ptp_tap_timeout(hid_dev_t *hd) {
    if (!hd || !hd->ptp_tap_active) {
        return;
    }
    u32 now = (u32)oa_clock_ms();
    if ((u32)(now - hd->ptp_last_ms) <= 120u) {
        return;
    }
    ptp_tap_finish(hd, now);
    hd->ptp_have = 0;
}

/* Huawei MateBook E Go cover precision touchpad (interface 2, report ID 7).
 * Each 5-byte finger record holds tip/in-range (2 bits), contact id (4 bits),
 * 2 constant bits, absolute X (16-bit, 0..1480) and Y (16-bit, 0..800).
 * Map the primary finger's absolute delta onto the 2560x1600 logical screen. */
static void ptp_chunk(hid_dev_t *hd, const u8 *p) {
    u32 fingers = hd->ptp_fingers;
    if (fingers == 0u || fingers > 5u) {
        fingers = 5u;
    }
    int chosen = -1;
    u32 cx = 0, cy = 0;
    u8 contact = 0;
    for (u32 f = 0; f < fingers; f++) {
        u32 base = f * 5u;
        int bit = (int)(base * 8u);
        /* bit0 is confidence, bit1 is tip switch */
        if (!(hid_field_u32(p, bit + 1, 1) & 1u)) {
            continue;
        }
        chosen = (int)f;
        contact = (u8)hid_field_u32(p, bit + 2, 4);
        cx = hid_field_u32(p, bit + 8, 16);
        cy = hid_field_u32(p, bit + 24, 16);
        break;
    }
    u32 now = (u32)oa_clock_ms();
    if (hd->ptp_logs < 6) {
        hd->ptp_logs++;
        usb_xhci_log("[usb] ptp if=%u f=%d c=%u x=%u y=%u raw="
                     "%02x %02x %02x %02x %02x\n",
                     hd->interface, chosen, (unsigned)contact, cx, cy, p[0],
                     p[1], p[2], p[3], p[4]);
    }
    u8 b = hid_field_u32(p, 224, 1) ? 1u : 0u;
    u8 oldb = hd->prev_buttons;
    u8 newb = (u8)((oldb & ~1u) | b);
    int left_old = (oldb & 1u) != 0u;
    int left_new = (newb & 1u) != 0u;
    int press_edge = left_new && !left_old;
    int release_edge = !left_new && left_old;
    if (newb != oldb) {
        hd->prev_buttons = newb;
        static int button_logs;
        if (button_logs < 24) {
            button_logs++;
            usb_xhci_log("[usb] ptp button if=%u btn=%u f=%d cid=%u cc=%u "
                         "x=%u y=%u p0=%02x p25=%02x p26=%02x p27=%02x "
                         "p28=%02x\n",
                         hd->interface, (unsigned)b, chosen,
                         (unsigned)contact, p[27], cx, cy, p[0], p[25],
                         p[26], p[27], p[28]);
        }
        oa_input_event_t bev;
        usb_xhci_memset(&bev, 0, sizeof(bev));
        bev.type = OA_INPUT_EVENT_MOUSE;
        bev.value = (int)newb;
        hid_emit(&bev);
    } else if (b) {
        static int hold_logs;
        if (hold_logs < 24) {
            hold_logs++;
            usb_xhci_log("[usb] ptp hold if=%u f=%d cid=%u cc=%u x=%u y=%u "
                         "p0=%02x p25=%02x p26=%02x p27=%02x p28=%02x\n",
                         hd->interface, chosen, (unsigned)contact, p[27],
                         cx, cy, p[0], p[25], p[26], p[27], p[28]);
        }
    }
    if (chosen < 0) {
        ptp_tap_finish(hd, now);
        hd->ptp_drag_active = 0;
        hd->ptp_have = 0;
        hd->ptp_last_ms = now;
        return;
    }
    int same = hd->ptp_have && hd->ptp_finger == (u8)chosen &&
               hd->ptp_contact == contact;
    if (!same) {
        hd->ptp_tap_active = p[27] <= 1u;
        hd->ptp_tap_start_ms = now;
        hd->ptp_tap_x = (u16)cx;
        hd->ptp_tap_y = (u16)cy;
        hd->ptp_tap_finger = (u8)chosen;
        hd->ptp_tap_contact = contact;
        hd->ptp_tap_btn = 0;
        hd->ptp_drag_active = 0;
        hd->ptp_drag_x = (u16)cx;
        hd->ptp_drag_y = (u16)cy;
    } else if (hd->ptp_tap_active) {
        u32 tdx = cx > hd->ptp_tap_x ? cx - hd->ptp_tap_x
                                     : hd->ptp_tap_x - cx;
        u32 tdy = cy > hd->ptp_tap_y ? cy - hd->ptp_tap_y
                                     : hd->ptp_tap_y - cy;
        if (p[27] > 1u || tdx > 24u || tdy > 24u ||
            (u32)(now - hd->ptp_tap_start_ms) > 220u) {
            hd->ptp_tap_active = 0;
        }
    }
    if (hd->ptp_tap_active && b) {
        hd->ptp_tap_btn = 1;
    }
    if (press_edge) {
        hd->ptp_drag_active = 0;
        hd->ptp_drag_x = (u16)cx;
        hd->ptp_drag_y = (u16)cy;
    }
    int allow_move = 1;
    if (left_new) {
        if (!hd->ptp_drag_active) {
            u32 ddx = cx > hd->ptp_drag_x ? cx - hd->ptp_drag_x
                                          : hd->ptp_drag_x - cx;
            u32 ddy = cy > hd->ptp_drag_y ? cy - hd->ptp_drag_y
                                          : hd->ptp_drag_y - cy;
            allow_move = 0;
            if (ddx > 24u || ddy > 24u) {
                /* Start dragging from here after overcoming click pressure
                 * jitter; no initial cursor jump. */
                hd->ptp_drag_active = 1;
            }
        }
    } else {
        if (release_edge) {
            allow_move = 0;
        }
        hd->ptp_drag_active = 0;
    }
    i32 dxr = (i32)cx - (i32)hd->ptp_last_x;
    i32 dyr = (i32)cy - (i32)hd->ptp_last_y;
    if (same && (now - hd->ptp_last_ms) > 150u) {
        same = 0; /* gesture pause: treat as a fresh touch */
    }
    if (same && (dxr > 400 || dxr < -400 || dyr > 300 || dyr < -300)) {
        same = 0; /* dropped lift report: do not teleport the cursor */
    }
    if (same && (dxr || dyr) && allow_move) {
        i64 ax = hd->ptp_rem_x + (i64)dxr * 2560LL;
        i32 dx = (i32)(ax / 1480LL);
        hd->ptp_rem_x = ax - (i64)dx * 1480LL;
        i64 ay = hd->ptp_rem_y + (i64)dyr * 1600LL;
        i32 dy = (i32)(ay / 800LL);
        hd->ptp_rem_y = ay - (i64)dy * 800LL;
        if (dx || dy) {
            if (hd->ptp_move_logs < 8) {
                hd->ptp_move_logs++;
                usb_xhci_log("[usb] ptp move if=%u dx=%d dy=%d\n",
                             hd->interface, (int)dx, (int)dy);
            }
            if (hd->prev_buttons & 1u) {
                static int btnmove_logs;
                if (btnmove_logs < 16) {
                    btnmove_logs++;
                    usb_xhci_log("[usb] ptp btnmove if=%u dx=%d dy=%d "
                                 "x=%u y=%u\n",
                                 hd->interface, (int)dx, (int)dy, cx, cy);
                }
            }
            oa_input_event_t ev;
            usb_xhci_memset(&ev, 0, sizeof(ev));
            ev.type = OA_INPUT_EVENT_MOUSE;
            ev.value = (int)(hd->prev_buttons & 7u);
            ev.x = dx;
            ev.y = dy;
            ev.wheel = 0;
            hid_emit(&ev);
        }
    }
    hd->ptp_have = 1;
    hd->ptp_finger = (u8)chosen;
    hd->ptp_contact = contact;
    hd->ptp_last_x = (u16)cx;
    hd->ptp_last_y = (u16)cy;
    hd->ptp_last_ms = now;
}

static void ptp_mouse_buttons(hid_dev_t *hd, u8 buttons) {
    buttons &= 7u;
    u8 old = hd->prev_buttons;
    u8 nb = (u8)((old & ~7u) | buttons);
    if (nb == old) {
        return;
    }
    hd->prev_buttons = nb;
    static int button_logs;
    if (button_logs < 24) {
        button_logs++;
        usb_xhci_log("[usb] mouse button if=%u btn=%u\n", hd->interface,
                     (unsigned)buttons);
    }
    oa_input_event_t ev;
    usb_xhci_memset(&ev, 0, sizeof(ev));
    ev.type = OA_INPUT_EVENT_MOUSE;
    ev.value = (int)nb;
    hid_emit(&ev);
}

static int ptp_report_valid(const u8 *p) {
    if (!p || (p[28] & 0xfeu) != 0u) {
        return 0;
    }
    u32 active = 0;
    for (u32 f = 0; f < 5u; f++) {
        const u8 *fp = p + f * 5u;
        if (fp[0] & 0xc0u) {
            return 0;
        }
        if ((fp[0] & 3u) == 0u) {
            if (fp[0] != 0u || fp[1] || fp[2] || fp[3] || fp[4]) {
                return 0;
            }
            continue;
        }
        active++;
        u32 x = (u32)fp[1] | ((u32)fp[2] << 8);
        u32 y = (u32)fp[3] | ((u32)fp[4] << 8);
        if (x > 1480u || y > 800u) {
            return 0;
        }
    }
    return active == p[27];
}

static void ptp_stream_drop(hid_dev_t *hd, u32 drop) {
    if (drop == 0u || drop > hd->ptp_stream_len) {
        return;
    }
    hd->ptp_stream_len = (u8)(hd->ptp_stream_len - drop);
    if (hd->ptp_stream_len) {
        usb_xhci_memcpy(hd->ptp_stream, hd->ptp_stream + drop,
                        hd->ptp_stream_len);
    }
}

static void ptp_feed(hid_dev_t *hd, const u8 *data, u32 len) {
    if (!hd || !data || hd->ptp_report_id == 0) {
        return;
    }
    if ((u32)hd->ptp_stream_len + len > sizeof(hd->ptp_stream)) {
        static int overflow_logs;
        if (overflow_logs < 4) {
            overflow_logs++;
            usb_xhci_log("[usb] ptp stream reset sl=%u len=%u\n",
                         hd->ptp_stream_len, len);
        }
        hd->ptp_stream_len = 0;
    }
    hd->ptp_stream_ms = (u32)oa_clock_ms();
    usb_xhci_memcpy(hd->ptp_stream + hd->ptp_stream_len, data, len);
    hd->ptp_stream_len = (u8)(hd->ptp_stream_len + len);
    while (hd->ptp_stream_len >= 29u) {
        if (!ptp_report_valid(hd->ptp_stream)) {
            u32 drop = 0;
            for (u32 k = 1; k + 29u <= hd->ptp_stream_len; k++) {
                if (ptp_report_valid(hd->ptp_stream + k)) {
                    drop = k;
                    break;
                }
            }
            if (drop == 0u && hd->ptp_stream_len > 28u) {
                drop = hd->ptp_stream_len - 28u;
            }
            static int resync_logs;
            if (resync_logs < 8) {
                resync_logs++;
                usb_xhci_log("[usb] ptp resync drop=%u sl=%u\n", drop,
                             hd->ptp_stream_len);
            }
            ptp_stream_drop(hd, drop);
            if (hd->ptp_stream_len < 29u) {
                break;
            }
            continue;
        }
        g_mouse_reports++;
        ptp_chunk(hd, hd->ptp_stream);
        ptp_stream_drop(hd, 29u);
    }
}

void usb_xhci_hid_poll(void) {
    g_hid_polls++;
    for (int i = 0; i < 4; i++) {
        hid_dev_t *hd = &g_hids[i];
        if (!hd->used || !hd->dev) {
            continue;
        }
        if (hd->ptp_report_id) {
            ptp_tap_timeout(hd);
        }
        if (hd->proto_target && hd->proto_retries < 6) {
            u32 pnow = (u32)oa_clock_ms();
            if (hd->proto_next_ms == 0 || pnow >= hd->proto_next_ms) {
                hd->proto_next_ms = pnow + 50u;
                hd->proto_retries++;
                if (hd->ptp_report_id) {
                    u8 im = 3;
                    (void)usb_xhci_hid_set_feature(hd->dev, hd->interface, 10,
                                                   &im, 1);
                }
                int sr = usb_xhci_hid_set_protocol(hd->dev, hd->interface, 1);
                u8 pv = 0xff;
                int gr = usb_xhci_hid_get_protocol(hd->dev, hd->interface, &pv);
                usb_xhci_log("[usb] hid proto poll if=%u n=%u set=%d get=%d "
                             "val=%u\n",
                             hd->interface, hd->proto_retries, sr, gr, pv);
                if (gr >= 0 && pv == 1) {
                    hd->proto_target = 0;
                } else if (hd->proto_retries >= 6) {
                    hd->proto_target = 0;
                }
            }
        }
        u32 len = hd->max_packet;
        int ret = 0;
        if (ret <= 0) {
            ret = usb_xhci_interrupt(hd->dev, hd->endpoint_in,
                                     hd->report_buf, (u16)len);
        }
        if (ret <= 0 && !hd->ptp_report_id && (hd->kind & 2) &&
            hd->layout.valid && !hd->no_ctrl) {
            u32 now = (u32)oa_clock_ms();
            if (hd->ctrl_next_ms == 0 || now >= hd->ctrl_next_ms) {
                hd->ctrl_next_ms = now + 8u;
                int cr = usb_xhci_control(
                    hd->dev->address, 0xA1, 0x01,
                    (u16)(0x0100u | (hd->layout.report_id & 0xffu)),
                    hd->interface, hd->report_buf,
                    (u16)hd->layout.report_bytes);
                if (cr > 0) {
                    ret = cr;
                    if (hd->ctrl_logs < 8) {
                        hd->ctrl_logs++;
                        usb_xhci_log("[usb] mouse ctrl if=%u rid=%u rc=%d "
                                     "data=%02x %02x %02x %02x %02x %02x\n",
                                     hd->interface, hd->layout.report_id, cr,
                                     hd->report_buf[0], hd->report_buf[1],
                                     hd->report_buf[2], hd->report_buf[3],
                                     hd->report_buf[4], hd->report_buf[5]);
                    }
                } else {
                    if (hd->ctrl_logs < 8) {
                        hd->ctrl_logs++;
                        usb_xhci_log("[usb] mouse ctrl if=%u rid=%u failed rc=%d\n",
                                     hd->interface, hd->layout.report_id, cr);
                    }
                    hd->no_ctrl = 1;
                }
            }
        }
        if (ret <= 0) {
            continue;
        }
        const u8 *rep = hd->report_buf;
        u32 rlen = (u32)ret;
        int boot_kbd_frame =
            (hd->kind & 1) &&
            ((rlen == 8u) ||
             (hd->kbd_report_id && rlen == 9u &&
              rep[0] == hd->kbd_report_id));
        if ((!boot_kbd_frame && hd->raw_logs < 16) ||
            (boot_kbd_frame && hd->kbd_raw_logs < 3)) {
            if (!boot_kbd_frame) {
                hd->raw_logs++;
            } else {
                hd->kbd_raw_logs++;
            }
            usb_xhci_log("[usb] hidraw if=%u ep=%02x len=%d sl=%u: "
                         "%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                         hd->interface, hd->endpoint_in, ret,
                         (unsigned)hd->ptp_stream_len,
                         hd->report_buf[0], hd->report_buf[1],
                         hd->report_buf[2], hd->report_buf[3],
                         hd->report_buf[4], hd->report_buf[5],
                         hd->report_buf[6], hd->report_buf[7],
                         hd->report_buf[8], hd->report_buf[9]);
        }
        int handled = 0;
        int kbd_frame =
            (hd->kind & 1) &&
            ((rlen == 8u) ||
             (hd->kbd_report_id && rlen == 9u &&
              rep[0] == hd->kbd_report_id));
        if (hd->ptp_report_id) {
            u32 now_ms = (u32)oa_clock_ms();
            if (hd->ptp_stream_len > 0 &&
                (u32)(now_ms - hd->ptp_stream_ms) > 120u) {
                static int stale_logs;
                if (stale_logs < 8) {
                    stale_logs++;
                    usb_xhci_log("[usb] ptp stale drop=%u\n",
                                 hd->ptp_stream_len);
                }
                hd->ptp_stream_len = 0;
                hd->ptp_have = 0;
            }
            /* A real boot-keyboard frame can arrive between PTP stream
             * fragments on the shared endpoint.  Avoid feeding it into the
             * byte stream when it clearly carries key/modifier state. */
            int kbd_sig = 0;
            if (kbd_frame) {
                u32 base = (rlen == 9u) ? 1u : 0u;
                u32 mods = rep[base];
                int any_key = 0;
                int keys_ok = 1;
                int prev_keys = 0;
                for (u32 k = base + 2u; k < base + 8u && k < rlen; k++) {
                    if (rep[k]) {
                        any_key = 1;
                        if (rep[k] < 4u || rep[k] > 0x65u) {
                            keys_ok = 0;
                        }
                    }
                }
                for (u32 k = 0; k < 6u; k++) {
                    if (hd->prev_keys[k]) {
                        prev_keys = 1;
                    }
                }
                if (rep[base + 1u] == 0u && keys_ok &&
                    (mods || any_key || prev_keys || hd->prev_mods)) {
                    kbd_sig = 1;
                }
            }
            int is_kbd = kbd_frame && (hd->ptp_stream_len == 0 || kbd_sig);
            int id12_mouse = !is_kbd && hd->layout.valid &&
                             hd->layout.report_id == 12u &&
                             rlen == 6u && rep[0] == 12u;
            int short_mouse = !is_kbd && !id12_mouse &&
                              hd->ptp_stream_len == 0 &&
                              rlen >= 3u && rlen <= 6u &&
                              hd->layout.valid &&
                              hd->layout.report_id == 12u;
            if (id12_mouse || short_mouse) {
                u8 buttons;
                if (rlen == 6u && rep[0] == 12u) {
                    buttons = (u8)(rep[1] & 7u);
                } else {
                    buttons = (u8)(rep[0] & 7u);
                }
                static int short_mouse_logs;
                if (short_mouse_logs < 24) {
                    short_mouse_logs++;
                    usb_xhci_log("[usb] short mouse if=%u len=%u: "
                                 "%02x %02x %02x %02x %02x %02x\n",
                                 hd->interface, rlen, rep[0], rep[1],
                                 rep[2], rep[3], rep[4],
                                 rlen > 5u ? rep[5] : 0);
                }
                ptp_mouse_buttons(hd, buttons);
                handled = 1;
            } else if (!is_kbd && (hd->ptp_stream_len > 0 ||
                                   rlen >= 29u ||
                                   (rlen >= 7u && rlen <= 28u))) {
                ptp_feed(hd, rep, rlen);
                handled = 1;
            } else if (!is_kbd && rlen >= 2u && rlen < 29u) {
                static int short_logs;
                if (short_logs < 16) {
                    short_logs++;
                    usb_xhci_log("[usb] short if=%u len=%u: "
                                 "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                                 hd->interface, rlen, rep[0], rep[1],
                                 rep[2], rep[3], rep[4], rep[5], rep[6],
                                 rlen > 7u ? rep[7] : 0);
                }
            }
        }
        if (!handled && !kbd_frame && (hd->kind & 2)) {
            if (hd->layout.valid) {
                if (rlen >= hd->layout.report_bytes &&
                    (hd->layout.report_id == 0 ||
                     rep[0] == hd->layout.report_id)) {
                    g_mouse_reports++;
                    mouse_report(hd, rep, rlen);
                    handled = 1;
                } else if (hd->layout.report_id && rlen >= 3u &&
                           rlen + 1u == hd->layout.report_bytes) {
                    /* Mouse payload without report ID. */
                    hid_mouse_layout_t saved = hd->layout;
                    hd->layout.report_id = 0;
                    hd->layout.report_bytes = (u8)rlen;
                    if (hd->layout.button_bit >= 8) {
                        hd->layout.button_bit -= 8;
                    }
                    if (hd->layout.x_bit >= 8) {
                        hd->layout.x_bit -= 8;
                    }
                    if (hd->layout.y_bit >= 8) {
                        hd->layout.y_bit -= 8;
                    }
                    if (hd->layout.wheel_bit >= 8) {
                        hd->layout.wheel_bit -= 8;
                    }
                    g_mouse_reports++;
                    mouse_report(hd, rep, rlen);
                    hd->layout = saved;
                    handled = 1;
                }
            } else if (hd->fallback_mouse) {
                g_mouse_reports++;
                mouse_report(hd, rep, rlen);
                handled = 1;
            }
        }
        if (!handled && (hd->kind & 1) && hd->has_keyboard) {
            if (rlen == 8u) {
                /* Device still emits boot-protocol frames (no report ID)
                 * even after SET_PROTOCOL(Report). */
                g_keyboard_reports++;
                keyboard_report(hd, rep, rlen);
            } else if (hd->kbd_report_id && rlen >= 9u &&
                       rep[0] == hd->kbd_report_id) {
                g_keyboard_reports++;
                keyboard_report(hd, rep + 1u, rlen - 1u);
            }
        }
    }
}

/* ---- forward declarations ------------------------------------------------ */

static int usb_device_connected(usb_xhci_device_t *dev);
static int hub_probe(usb_xhci_device_t *dev);

/* ---- storage (BOT/SCSI) -------------------------------------------------- */

static int bulk_transfer_timeout(xhci_t *h, int in, const void *buf, u32 len,
                                 u32 timeout_ms) {
    if (!h->bulk_open || !buf || len == 0) {
        return -1;
    }
    if (timeout_ms == 0) {
        timeout_ms = USB_BULK_TIMEOUT_MS;
    }
    u64 phys = dma_phys_ptr(buf);
    h->xfer_done = 0;
    h->xfer_code = 0;
    h->xfer_len = 0;
    h->xfer_planned = len;
    u64 trb = ring_push(in ? h->bin : h->bout,
                        in ? h->bin_phys : h->bout_phys,
                        in ? &h->bin_enq : &h->bout_enq,
                        in ? &h->bin_cycle : &h->bout_cycle,
                        (u32)phys, (u32)(phys >> 32), len,
                        TRB_TYPE(TRB_NORMAL) | TRB_ISP | TRB_IOC |
                            (in ? TRB_DIR_IN : 0));
    h->xfer_trb = trb;
    doorbell(h, h->slot, in ? h->bin_dci : h->bout_dci);
    u32 t0 = sc_now_ms();
    u32 spins = 0;
    while (!h->xfer_done) {
        events(h);
        if (h->xfer_done) {
            break;
        }
        if (sc_elapsed_ms(t0, timeout_ms) || ++spins > 500000u) {
            break;
        }
        sc_delay_us(100);
    }
    if (!h->xfer_done) {
        usb_xhci_log("[usb] bulk timeout in=%d len=%u\n", in, len);
        return -120;
    }
    if (h->xfer_code != CC_OK && h->xfer_code != CC_SHORT) {
        usb_xhci_log("[usb] bulk err code=%u in=%d\n", h->xfer_code, in);
        return -130 - (int)h->xfer_code;
    }
    return (int)h->xfer_len;
}

static int bulk_transfer(xhci_t *h, int in, const void *buf, u32 len) {
    return bulk_transfer_timeout(h, in, buf, len, USB_BULK_TIMEOUT_MS);
}

/* Cancel any pending bulk TRBs and restore both BOT endpoint rings after a
 * stall/timeout.  Without this a removed SD card leaves the endpoint halted
 * and every later block request pays the full transfer timeout again. */
static void bulk_recover(xhci_t *h) {
    if (!h || !h->bulk_open) {
        return;
    }
    u32 slot = (u32)h->slot << 24;
    u32 in_tag = slot | ((u32)h->bin_dci << 16);
    u32 out_tag = slot | ((u32)h->bout_dci << 16);
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_STOP_EP) | in_tag);
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_STOP_EP) | out_tag);
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_RESET_EP) | in_tag);
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_RESET_EP) | out_tag);
    xhci_cmd(h, (u32)h->bin_phys | 1u, (u32)(h->bin_phys >> 32), 0,
             TRB_TYPE(TRB_SET_DEQ) | in_tag);
    xhci_cmd(h, (u32)h->bout_phys | 1u, (u32)(h->bout_phys >> 32), 0,
             TRB_TYPE(TRB_SET_DEQ) | out_tag);
    usb_xhci_memset(h->bin, 0, RING_BYTES);
    usb_xhci_memset(h->bout, 0, RING_BYTES);
    h->bin_enq = 0;
    h->bout_enq = 0;
    h->bin_cycle = 1;
    h->bout_cycle = 1;
    h->xfer_trb = 0;
    h->xfer_done = 0;
    events(h);
    h->xfer_done = 0;
    int r0 = usb_control_transfer(h->storage_addr, 0, 0x21, 0xFF, 0,
                                  h->storage_intf, 0, 0, 1000);
    int r1 = usb_control_transfer(h->storage_addr, 0, 0x02, 0x01, 0,
                                  h->storage_ep_in, 0, 0, 1000);
    int r2 = usb_control_transfer(h->storage_addr, 0, 0x02, 0x01, 0,
                                  h->storage_ep_out, 0, 0, 1000);
    h->xfer_trb = 0;
    h->xfer_done = 0;
    usb_xhci_log("[usb] recover bot=%d hin=%d hout=%d\n", r0, r1, r2);
}

static int bulk_configure(xhci_t *h, usb_xhci_device_t *ud) {
    u8 in_addr = 0, out_addr = 0;
    u16 in_mps = 512, out_mps = 512;
    for (int i = 0; i < ud->num_endpoints; i++) {
        u8 attr = ud->ep[i].attributes & 0x03;
        if (attr != USB_XHCI_EP_BULK) {
            continue;
        }
        if (ud->ep[i].address & 0x80) {
            in_addr = ud->ep[i].address;
            in_mps = ud->ep[i].max_packet_size;
        } else {
            out_addr = ud->ep[i].address;
            out_mps = ud->ep[i].max_packet_size;
        }
    }
    if (in_addr == 0 || out_addr == 0) {
        return -1;
    }
    if (in_mps == 0 || in_mps > 1024) in_mps = 512;
    if (out_mps == 0 || out_mps > 1024) out_mps = 512;
    h->bin_dci = (u8)((in_addr & 0x0f) * 2 + 1);
    h->bout_dci = (u8)((out_addr & 0x0f) * 2);
    h->bin_mps = in_mps;
    h->bout_mps = out_mps;
    h->storage_addr = ud->address;
    h->storage_intf = ud->num_interfaces > 0 ? ud->intf[0].number : 0;
    h->storage_ep_in = in_addr;
    h->storage_ep_out = out_addr;
    h->bin = dma_alloc(RING_BYTES, RING_BYTES, &h->bin_phys);
    h->bout = dma_alloc(RING_BYTES, RING_BYTES, &h->bout_phys);
    h->xbuf_size = USB_BLK_CHUNK;
    h->xbuf = dma_alloc(h->xbuf_size, 64, &h->xbuf_phys);
    h->botbuf = dma_alloc(128, 64, &h->botbuf_phys);
    if (!h->bin || !h->bout || !h->xbuf || !h->botbuf) {
        return -1;
    }
    usb_xhci_memset(h->bin, 0, RING_BYTES);
    usb_xhci_memset(h->bout, 0, RING_BYTES);
    usb_xhci_memset(h->xbuf, 0, h->xbuf_size);
    usb_xhci_memset(h->botbuf, 0, 128);
    h->bin_enq = h->bout_enq = 0;
    h->bin_cycle = h->bout_cycle = 1;

    u32 *icc = (u32 *)h->inctx;
    u32 *slot = (u32 *)(h->inctx + h->csz);
    usb_xhci_memset(h->inctx, 0, h->csz * 33);
    u8 maxdci = h->bin_dci > h->bout_dci ? h->bin_dci : h->bout_dci;
    icc[1] = 1u | (1u << h->bin_dci) | (1u << h->bout_dci);
    slot[0] = ((u32)h->speed << 20) | ((u32)maxdci << 27);
    slot[1] = (u32)h->port << 16;
    slot[3] = (u32)(h->hw_addr ? h->hw_addr : h->addr) | (2u << 27);
    u32 *ep = (u32 *)(h->inctx + h->csz * (1 + h->bin_dci));
    ep[0] = 0;
    ep[1] = (3u << 1) | (6u << 3) | ((u32)in_mps << 16);
    ep[2] = (u32)(h->bin_phys | 1);
    ep[3] = (u32)(h->bin_phys >> 32);
    ep[4] = (u32)in_mps | ((u32)in_mps << 16);
    ep = (u32 *)(h->inctx + h->csz * (1 + h->bout_dci));
    ep[0] = 0;
    ep[1] = (3u << 1) | (2u << 3) | ((u32)out_mps << 16);
    ep[2] = (u32)(h->bout_phys | 1);
    ep[3] = (u32)(h->bout_phys >> 32);
    ep[4] = (u32)out_mps | ((u32)out_mps << 16);
    int code = xhci_cmd(h, (u32)h->inctx_phys, (u32)(h->inctx_phys >> 32), 0,
                        TRB_TYPE(TRB_CONFIG_EP) | ((u32)h->slot << 24));
    if (code != CC_OK) {
        usb_xhci_log("[usb] bulk configure failed code=%d\n", code);
        return -1;
    }
    h->bulk_open = 1;
    return 0;
}

static int bot_cmd_timeout(xhci_t *h, const u8 *cdb, u8 cdb_len, void *data,
                           u32 len, int in, u32 timeout_ms) {
    u8 *cbw = h->botbuf;
    u8 *csw = h->botbuf + 64;
    usb_xhci_memset(cbw, 0, 32);
    u32 tag = ++h->bot_tag;
    *(u32 *)(cbw + 0) = 0x43425355u;
    *(u32 *)(cbw + 4) = tag;
    *(u32 *)(cbw + 8) = len;
    cbw[12] = in ? 0x80 : 0x00;
    cbw[13] = 0;
    cbw[14] = cdb_len;
    usb_xhci_memcpy(cbw + 15, cdb, cdb_len);
    int r = bulk_transfer_timeout(h, 0, cbw, 31, timeout_ms);
    if (r != 31) {
        return r < 0 ? r : -101;
    }
    if (len != 0 && data != 0) {
        r = bulk_transfer_timeout(h, in, data, len, timeout_ms);
        if (r != (int)len) {
            return r < 0 ? r : -102;
        }
    }
    usb_xhci_memset(csw, 0, 16);
    r = bulk_transfer_timeout(h, 1, csw, 13, timeout_ms);
    if (r != 13) {
        return r < 0 ? r : -103;
    }
    if (*(u32 *)(csw + 0) != 0x53425355u || *(u32 *)(csw + 4) != tag) {
        h->bot_fail++;
        usb_xhci_log("[usb] bot bad op=%02x lba=%llu n=%u tag=%u sig=%08x "
                     "got=%08x st=%u code=%u len=%u\n",
                     h->bot_op, (unsigned long long)h->bot_lba,
                     h->bot_blocks, tag, *(u32 *)(csw + 0),
                     *(u32 *)(csw + 4), csw[12], h->xfer_code,
                     h->xfer_len);
        usb_xhci_log("[usb] csw %02x %02x %02x %02x %02x %02x %02x "
                     "%02x %02x %02x %02x %02x %02x\n",
                     csw[0], csw[1], csw[2], csw[3], csw[4], csw[5],
                     csw[6], csw[7], csw[8], csw[9], csw[10], csw[11],
                     csw[12]);
        usb_xhci_log("[usb] ring bin=%u/%u bout=%u/%u evt=%u/%u/%u/%u "
                     "fb=%u fail=%u\n",
                     h->bin_enq, h->bin_cycle, h->bout_enq, h->bout_cycle,
                     h->evt_seen, h->evt_wraps, h->evt_deq, h->evt_cycle,
                     h->evt_fallback, h->bot_fail);
        return -104;
    }
    if (csw[12] != 0) {
        return -105;
    }
    return 0;
}

static int bot_cmd(xhci_t *h, const u8 *cdb, u8 cdb_len, void *data, u32 len,
                   int in) {
    return bot_cmd_timeout(h, cdb, cdb_len, data, len, in,
                           USB_BULK_TIMEOUT_MS);
}

static u32 be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static int scsi_inquiry(xhci_t *h) {
    u8 cdb[6] = {0x12, 0, 0, 0, 36, 0};
    if (bot_cmd(h, cdb, sizeof(cdb), h->xbuf, 36, 1) != 0) {
        return -1;
    }
    char ven[9], prod[17];
    usb_xhci_memcpy(ven, h->xbuf + 8, 8);
    usb_xhci_memcpy(prod, h->xbuf + 16, 16);
    ven[8] = 0;
    prod[16] = 0;
    usb_xhci_log("[usb] storage '%s' '%s'\n", ven, prod);
    return 0;
}

static int scsi_read_capacity_timeout(xhci_t *h, u32 timeout_ms) {
    u8 cdb[10] = {0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int rc = bot_cmd_timeout(h, cdb, sizeof(cdb), h->xbuf, 8, 1,
                             timeout_ms);
    if (rc != 0) {
        return rc;
    }
    h->sectors = (u64)be32(h->xbuf) + 1;
    h->sector_size = be32(h->xbuf + 4);
    if (h->sector_size == 0) {
        h->sector_size = 512;
    }
    usb_xhci_log("[usb] storage %llu sectors x %u\n",
           (unsigned long long)h->sectors, h->sector_size);
    return 0;
}

static int scsi_read_capacity(xhci_t *h) {
    return scsi_read_capacity_timeout(h, USB_BULK_TIMEOUT_MS);
}

static int scsi_request_sense_timeout(xhci_t *h, u8 *out, u32 len,
                                      u32 timeout_ms) {
    u8 cdb[6] = {0x03, 0, 0, 0, (u8)len, 0};
    if (!h || !out || len == 0 || len > h->xbuf_size) {
        return -1;
    }
    h->bot_op = cdb[0];
    h->bot_lba = 0;
    h->bot_blocks = 0;
    int rc = bot_cmd_timeout(h, cdb, sizeof(cdb), h->xbuf, len, 1,
                             timeout_ms);
    if (rc != 0) {
        return rc;
    }
    usb_xhci_memcpy(out, h->xbuf, len);
    return 0;
}

static int scsi_test_unit_ready_timeout(xhci_t *h, u32 timeout_ms) {
    u8 cdb[6] = {0x00, 0, 0, 0, 0, 0};
    h->bot_op = cdb[0];
    h->bot_lba = 0;
    h->bot_blocks = 0;
    return bot_cmd_timeout(h, cdb, sizeof(cdb), 0, 0, 0, timeout_ms);
}

static int scsi_read10(xhci_t *h, u64 lba, u32 count, void *dst) {
    u8 cdb[10];
    u32 bytes = count * h->sector_size;
    if (bytes > h->xbuf_size) {
        return -1;
    }
    cdb[0] = 0x28;
    cdb[1] = 0;
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    cdb[6] = 0;
    cdb[7] = (u8)(count >> 8);
    cdb[8] = (u8)count;
    cdb[9] = 0;
    h->bot_op = cdb[0];
    h->bot_lba = lba;
    h->bot_blocks = count;
    int rc = bot_cmd(h, cdb, sizeof(cdb), h->xbuf, bytes, 1);
    if (rc != 0) {
        return rc;
    }
    if (dst && dst != h->xbuf) {
        usb_xhci_memcpy(dst, h->xbuf, bytes);
    }
    return 0;
}

static int scsi_write10(xhci_t *h, u64 lba, u32 count, const void *src) {
    u8 cdb[10];
    u32 bytes = count * h->sector_size;
    if (bytes > h->xbuf_size) {
        return -107;
    }
    if (src && src != h->xbuf) {
        usb_xhci_memcpy(h->xbuf, src, bytes);
    }
    cdb[0] = 0x2A;
    cdb[1] = 0;
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    cdb[6] = 0;
    cdb[7] = (u8)(count >> 8);
    cdb[8] = (u8)count;
    cdb[9] = 0;
    h->bot_op = cdb[0];
    h->bot_lba = lba;
    h->bot_blocks = count;
    return bot_cmd(h, cdb, sizeof(cdb), h->xbuf, bytes, 0);
}

static usb_blk_t *storage_slot_for(xhci_t *h) {
    for (int i = 0; i < g_storage_count; i++) {
        if (g_storage[i].h == h) {
            return &g_storage[i];
        }
    }
    if (g_storage_count >= USB_XHCI_MAX_STORAGE) {
        return 0;
    }
    usb_blk_t *slot = &g_storage[g_storage_count++];
    usb_xhci_memset(slot, 0, sizeof(*slot));
    slot->h = h;
    return slot;
}

static int usb_storage_probe(xhci_t *h, usb_xhci_device_t *ud) {
    if (bulk_configure(h, ud) != 0) {
        return -1;
    }
    usb_blk_t *slot = storage_slot_for(h);
    if (!slot) {
        return -1;
    }
    usb_xhci_memset(slot, 0, sizeof(*slot));
    slot->h = h;
    if (scsi_inquiry(h) != 0) {
        usb_xhci_log("[usb] inquiry failed\n");
        slot->failures = 1;
        return -1;
    }
    if (scsi_read_capacity(h) != 0) {
        usb_xhci_log("[usb] read capacity failed\n");
        slot->failures = 1;
        return -1;
    }
    usb_xhci_log("[usb] block device ready\n");
    return 0;
}

static void storage_mark_ok(usb_blk_t *st) {
    if (st) {
        st->failures = 0;
        st->probe_at = 0;
        st->need_reset = 0;
        st->need_port_reset = 0;
        st->transport_errors = 0;
    }
}

static int storage_transport_failure(usb_blk_t *st) {
    st->need_reset = 1;
    st->transport_errors++;
    if (st->transport_errors >= 2) {
        st->need_port_reset = 1;
    }
    return -1;
}

static int storage_recover_media(usb_blk_t *st) {
    if (!st || !st->h || !st->h->present) {
        return -1;
    }
    xhci_t *h = st->h;
    if (!h->dev) {
        /* Port disconnected; the root-port scan will re-enumerate it
         * automatically once the reader reconnects. */
        return -1;
    }
    if (!h->bulk_open) {
        st->need_port_reset = 1;
        return -1;
    }
    u8 sense[18];
    u8 key = 0;
    u8 asc = 0;
    u8 ascq = 0;
    if (st->need_reset) {
        bulk_recover(h);
        st->need_reset = 0;
    }
    /* A freshly inserted card commonly reports UNIT ATTENTION on the first
     * command.  TUR consumes it; REQUEST SENSE retrieves the reason and
     * clears the pending sense data so the retry can succeed. */
    int rc = scsi_test_unit_ready_timeout(h, USB_RECOVERY_TIMEOUT_MS);
    if (rc != 0) {
        if (rc != -105) {
            return storage_transport_failure(st);
        }
        int src = scsi_request_sense_timeout(h, sense, sizeof(sense),
                                             USB_RECOVERY_TIMEOUT_MS);
        if (src != 0) {
            return storage_transport_failure(st);
        }
        if (sense[0] == 0x70u) {
            key = sense[2] & 0x0fu;
            asc = sense[12];
            ascq = sense[13];
        }
        if (key == 0x06u || (key == 0x02u && asc == 0x04u)) {
            rc = scsi_test_unit_ready_timeout(h, USB_RECOVERY_TIMEOUT_MS);
            if (rc != 0) {
                if (rc != -105) {
                    return storage_transport_failure(st);
                }
                return -1;
            }
        } else {
            return -1;
        }
    }
    rc = scsi_read_capacity_timeout(h, USB_RECOVERY_TIMEOUT_MS);
    if (rc != 0) {
        if (rc == -105) {
            (void)scsi_request_sense_timeout(h, sense, sizeof(sense),
                                             USB_RECOVERY_TIMEOUT_MS);
            rc = scsi_read_capacity_timeout(h, USB_RECOVERY_TIMEOUT_MS);
        }
        if (rc != 0) {
            if (rc != -105) {
                return storage_transport_failure(st);
            }
            return -1;
        }
    }
    st->transport_errors = 0;
    if (key || asc || ascq) {
        usb_xhci_log("[usb] storage media recovered sense=%u/%02x/%02x\n",
                     key, asc, ascq);
    }
    return 0;
}

static void storage_mark_failed(usb_blk_t *st, int rc) {
    if (!st) {
        return;
    }
    if (st->failures == 0) {
        usb_xhci_log("[usb] storage I/O failed rc=%d\n", rc);
    }
    st->failures = 1;
    st->probe_at = 0;
    if (rc != -105) {
        st->need_reset = 1;
    }
}

static int xhci_attach(xhci_t *h, int port, int speed);

static void xhci_detach_device(xhci_t *h) {
    if (!h) {
        return;
    }
    if (h->slot != 0) {
        (void)xhci_cmd(h, 0, 0, 0,
                       TRB_TYPE(TRB_DISABLE_SLOT) | ((u32)h->slot << 24));
    }
    h->dev = 0;
    h->slot = 0;
    h->addr = 0;
    h->hw_addr = 0;
    h->naddr = 0;
    h->bulk_open = 0;
    h->storage_addr = 0;
    h->xfer_trb = 0;
    h->xfer_done = 0;
    h->cmd_slot = 0;
    h->sectors = 0;
    h->sector_size = 0;
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        h->ints[i].open = 0;
        h->ints[i].busy = 0;
        h->ints[i].done = 0;
    }
}

static int storage_reenumerate(usb_blk_t *st) {
    if (!st || !st->h || !st->h->present) {
        return -1;
    }
    xhci_t *h = st->h;
    int port = h->port;
    if (port <= 0) {
        return -1;
    }
    usb_xhci_log("[usb] %s port%d re-enumerate\n", hc_name(h), port);
    xhci_detach_device(h);
    st->failures = 1;
    st->probe_at = 0;
    st->need_reset = 0;
    st->need_port_reset = 0;
    st->transport_errors = 0;
    u32 sc = rd(h->op + OP_PORTSC(port));
    if (!(sc & PORT_CCS)) {
        return -1;
    }
    if (sc & PORT_CSC) {
        wr(h->op + OP_PORTSC(port), (sc & PORT_RW) | PORT_CSC | PORT_PEC);
    }
    int speed = port_reset(h, port);
    if (speed < 0) {
        return -1;
    }
    if (xhci_attach(h, port, speed) != 0) {
        return -1;
    }
    return 0;
}

static void usb_storage_poll(void) {
    u32 now = sc_now_ms();
    for (int i = 0; i < g_storage_count; i++) {
        usb_blk_t *st = &g_storage[i];
        if (st->failures == 0) {
            continue;
        }
        if (st->probe_at != 0 && !sc_elapsed_ms(st->probe_at, 1000u)) {
            continue;
        }
        st->probe_at = now ? now : 1u;
        if (st->need_port_reset) {
            if (storage_reenumerate(st) == 0 && st->failures == 0) {
                usb_xhci_log("[usb] storage online\n");
            }
            continue;
        }
        if (storage_recover_media(st) == 0) {
            storage_mark_ok(st);
            usb_xhci_log("[usb] storage online\n");
        }
    }
}

static int controller_has_storage(const xhci_t *h) {
    for (int i = 0; i < g_storage_count; i++) {
        if (g_storage[i].h == h) {
            return 1;
        }
    }
    return 0;
}

static void storage_port_lost(xhci_t *h) {
    for (int i = 0; i < g_storage_count; i++) {
        usb_blk_t *st = &g_storage[i];
        if (st->h != h) {
            continue;
        }
        st->failures = 1;
        st->probe_at = 0;
        st->need_reset = 0;
        st->need_port_reset = 0;
        st->transport_errors = 0;
    }
}

static int storage_slot_online(const usb_blk_t *st) {
    if (!st || !st->h || st->failures != 0) {
        return 0;
    }
    const xhci_t *h = st->h;
    return h->bulk_open && h->sector_size == 512 && h->sectors > 0;
}

static int storage_online_count(void) {
    int count = 0;
    for (int i = 0; i < g_storage_count; i++) {
        if (storage_slot_online(&g_storage[i])) {
            count++;
        }
    }
    return count;
}

int usb_xhci_storage_count(void) {
    return storage_online_count();
}

unsigned long long usb_xhci_storage_capacity(int index) {
    if (index < 0 || index >= g_storage_count) {
        return 0;
    }
    xhci_t *h = g_storage[index].h;
    if (!h || !h->bulk_open || h->sector_size == 0) {
        return 0;
    }
    if (h->sector_size != 512) {
        return 0;
    }
    return h->sectors;
}

int usb_xhci_storage_read(int index, unsigned long long lba, unsigned int count,
                        unsigned char *buf) {
    if (index < 0 || index >= g_storage_count || !buf || count == 0) {
        return -22;
    }
    usb_blk_t *st = &g_storage[index];
    xhci_t *h = st->h;
    if (!h || !h->bulk_open || h->sector_size != 512) {
        return -6;
    }
    if (st->failures > 0) {
        return -5;
    }
    if (lba >= h->sectors || count > h->sectors - lba) {
        return -22;
    }
    while (count > 0) {
        u32 chunk = count;
        u32 max = h->xbuf_size / 512u;
        if (chunk > max) {
            chunk = max;
        }
        int rc = scsi_read10(h, lba, chunk, h->xbuf);
        if (rc != 0) {
            usb_xhci_log("[usb] storage read fail lba=%llu n=%u rc=%d\n",
                         lba, chunk, rc);
            storage_mark_failed(st, rc);
            return rc < 0 ? rc : -5;
        }
        usb_xhci_memcpy(buf, h->xbuf, chunk * 512u);
        lba += chunk;
        count -= chunk;
        buf += (unsigned long)chunk * 512u;
    }
    storage_mark_ok(st);
    return 0;
}

int usb_xhci_storage_write(int index, unsigned long long lba,
                         unsigned int count, const unsigned char *buf) {
    if (index < 0 || index >= g_storage_count || !buf || count == 0) {
        return -22;
    }
    usb_blk_t *st = &g_storage[index];
    xhci_t *h = st->h;
    if (!h || !h->bulk_open || h->sector_size != 512) {
        return -6;
    }
    if (st->failures > 0) {
        return -5;
    }
    if (lba >= h->sectors || count > h->sectors - lba) {
        return -22;
    }
    while (count > 0) {
        u32 chunk = count;
        u32 max = h->xbuf_size / 512u;
        if (chunk > max) {
            chunk = max;
        }
        int rc = scsi_write10(h, lba, chunk, buf);
        if (rc != 0) {
            usb_xhci_log("[usb] storage write fail lba=%llu n=%u rc=%d\n",
                         lba, chunk, rc);
            storage_mark_failed(st, rc);
            return rc < 0 ? rc : -5;
        }
        lba += chunk;
        count -= chunk;
        buf += (unsigned long)chunk * 512u;
    }
    storage_mark_ok(st);
    return 0;
}

int usb_xhci_storage_flush(int index) {
    if (index < 0 || index >= g_storage_count) {
        return -22;
    }
    return 0;
}

/* ---- HID interface dispatch + hub --------------------------------------- */

/* Forward declarations for xHCI transfer helpers used during enumeration. */
static int submit_urb(urb_t *urb);

int usb_xhci_control(u8 addr, u8 request_type, u8 request, u16 value, u16 index,
                   void *data, u16 len) {
    return usb_control_transfer(addr, 0, request_type, request, value, index,
                                data, len, 1000);
}

int usb_xhci_interrupt(usb_xhci_device_t *dev, u8 endpoint, void *data, u16 len) {
    if (!dev) {
        return -1;
    }
    urb_t urb;
    usb_xhci_memset(&urb, 0, sizeof(urb));
    urb.device_address = dev->address;
    urb.endpoint = (u8)((endpoint & 0x7f) | 0x80);
    urb.transfer_buffer = (u8 *)data;
    urb.transfer_length = len;
    return submit_urb(&urb);
}

static void usb_dispatch_hid(usb_xhci_device_t *dev) {
    if (!dev) {
        return;
    }
    int handled = 0;
    if (dev->num_interfaces > 0) {
        for (int i = 0; i < dev->num_interfaces; i++) {
            usb_xhci_interface_t *it = &dev->intf[i];
            if (it->interface_class != USB_CLASS_HID) {
                continue;
            }
            usb_xhci_hid_interface_t info;
            usb_xhci_memset(&info, 0, sizeof(info));
            info.dev = dev;
            info.interface = it->number;
            info.subclass = it->interface_subclass;
            info.protocol = it->interface_protocol;
            info.ep_in = it->ep_in;
            info.ep_in_mps = it->ep_in_mps;
            usb_xhci_hid_attach(&info);
            handled++;
        }
    }
    if (!handled) {
        usb_xhci_hid_interface_t info;
        usb_xhci_memset(&info, 0, sizeof(info));
        info.dev = dev;
        info.interface = 0;
        info.subclass = dev->subclass;
        info.protocol = dev->protocol;
        u8 ep = 0;
        u16 mps = 8;
        for (int i = 0; i < dev->num_endpoints; i++) {
            u8 attr = dev->ep[i].attributes & 0x03;
            if (attr == USB_XHCI_EP_INTERRUPT && (dev->ep[i].address & 0x80)) {
                ep = dev->ep[i].address;
                mps = dev->ep[i].max_packet_size;
                break;
            }
        }
        info.ep_in = ep;
        info.ep_in_mps = mps;
        usb_xhci_hid_attach(&info);
    }
}

static int usb_control_transfer(u8 addr, u8 endpoint, u8 request_type,
                                u8 request, u16 value, u16 index, void *data,
                                u16 len, u32 timeout) {
    (void)timeout;
    urb_t urb;
    usb_xhci_memset(&urb, 0, sizeof(urb));
    urb.device_address = addr;
    urb.endpoint = endpoint & 0x7f;
    urb.request_type = request_type;
    urb.request = request;
    urb.value = value;
    urb.index = index;
    urb.transfer_buffer = (u8 *)data;
    urb.transfer_length = len;
    return submit_urb(&urb);
}

static int hub_get_port_status(usb_xhci_device_t *hub, u8 port, u32 *status) {
    return usb_control_transfer(
        hub->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_OTHER,
        USB_REQ_GET_STATUS, 0, port, status, 4, 1000);
}

static int hub_set_port_feature(usb_xhci_device_t *hub, u8 port, u8 feature) {
    return usb_control_transfer(
        hub->address, 0,
        USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_OTHER, USB_REQ_SET_FEATURE,
        feature, port, 0, 0, 1000);
}

static int hub_clear_port_feature(usb_xhci_device_t *hub, u8 port, u8 feature) {
    return usb_control_transfer(
        hub->address, 0,
        USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_OTHER, USB_REQ_CLEAR_FEATURE,
        feature, port, 0, 0, 1000);
}

static int hub_port_status_changed(usb_xhci_device_t *hub, u8 port) {
    u32 status = 0;
    (void)hub_get_port_status(hub, port, &status);
    if (!(status & USB_PORT_CONNECTION)) {
        return 0;
    }
    (void)hub_clear_port_feature(hub, port,
                                 HUB_FEATURE_C_PORT_CONNECTION);
    (void)hub_set_port_feature(hub, port, HUB_FEATURE_PORT_RESET);
    u32 reset_status = 0;
    for (int i = 0; i < 50; i++) {
        sc_delay_us(10000);
        (void)hub_get_port_status(hub, port, &reset_status);
        if (reset_status & 0x00100000u) {
            break;
        }
    }
    (void)hub_clear_port_feature(hub, port, HUB_FEATURE_C_PORT_RESET);
    sc_delay_us(100000);
    (void)hub_get_port_status(hub, port, &reset_status);
    if (!(reset_status & USB_PORT_ENABLE)) {
        return -1;
    }
    (void)hub_clear_port_feature(hub, port, HUB_FEATURE_C_PORT_RESET);
    u8 speed = USB_XHCI_SPEED_FULL;
    if (reset_status & (1u << 9)) {
        speed = USB_XHCI_SPEED_LOW;
    } else if (reset_status & (1u << 10)) {
        speed = USB_XHCI_SPEED_HIGH;
    }
    usb_xhci_device_t *dev = (usb_xhci_device_t *)usb_xhci_alloc(sizeof(*dev));
    if (!dev) {
        return -1;
    }
    dev->used = 1;
    dev->address = 0;
    dev->speed = speed;
    dev->parent = hub;
    dev->port = port;
    dev->hc = hub->hc;
    usb_alloc_device(dev);
    usb_xhci_log("[usb] hub port %u connected speed=%u\n", port, speed);
    return usb_device_connected(dev);
}

static int hub_probe(usb_xhci_device_t *dev) {
    if (!dev) {
        return -1;
    }
    usb_hub_desc_t hub_desc;
    usb_xhci_memset(&hub_desc, 0, sizeof(hub_desc));
    int ret = usb_control_transfer(
        dev->address, 0,
        USB_DIR_IN | USB_REQ_TYPE_CLASS | USB_REQ_TYPE_RECIP_DEVICE,
        HUB_REQ_GET_DESCRIPTOR, (USB_DESC_HUB << 8) | 0, 0, &hub_desc,
        sizeof(hub_desc), 1000);
    if (ret < 0) {
        usb_xhci_log("[usb] hub descriptor failed\n");
        return -1;
    }
    u8 ports = hub_desc.num_ports;
    if (ports == 0 || ports > 7) {
        ports = 7;
    }
    dev->maxchild = ports;
    dev->next = g_hubs;
    g_hubs = dev;
    usb_xhci_log("[usb] hub ports=%u\n", ports);
    for (u8 i = 1; i <= ports; i++) {
        (void)hub_set_port_feature(dev, i, HUB_FEATURE_PORT_POWER);
    }
    u32 wait_ms = (u32)hub_desc.power_good_delay * 2u;
    if (wait_ms < 100) {
        wait_ms = 100;
    }
    sc_delay_us(wait_ms * 1000u);
    for (int t = 0; t < 20; t++) {
        int found = 0;
        for (u8 i = 1; i <= ports; i++) {
            u32 status = 0;
            (void)hub_get_port_status(dev, i, &status);
            if (status & USB_PORT_CONNECTION) {
                g_port_up[i & 7] = 1;
                (void)hub_port_status_changed(dev, i);
                found = 1;
            }
        }
        if (found) {
            break;
        }
        sc_delay_us(200000);
    }
    return 0;
}

static void hid_log_hex(const char *tag, u8 iface, const u8 *buf, u32 len);

static int usb_device_connected(usb_xhci_device_t *dev) {
    u8 new_addr = g_next_addr++;
    if (usb_set_address(dev, new_addr) < 0) {
        return -1;
    }
    usb_device_desc_t dd;
    usb_xhci_memset(&dd, 0, sizeof(dd));
    if (usb_get_device_descriptor(dev, &dd) < 0) {
        usb_xhci_log("[usb] get device descriptor failed\n");
        return -1;
    }
    dev->vendor = dd.id_vendor;
    dev->product = dd.id_product;
    dev->class = dd.device_class;
    dev->subclass = dd.device_subclass;
    dev->protocol = dd.device_protocol;
    usb_config_desc_t cd;
    usb_xhci_memset(&cd, 0, sizeof(cd));
    if (usb_get_config_descriptor(dev, &cd) < 0) {
        usb_xhci_log("[usb] get config descriptor failed\n");
        return -1;
    }
    if (cd.total_length > 0 && cd.total_length <= 512) {
        u8 *cfg = (u8 *)usb_xhci_alloc(cd.total_length);
        if (cfg) {
            int r = usb_control_transfer(
                dev->address, 0,
                USB_DIR_IN | USB_REQ_TYPE_STANDARD | USB_REQ_TYPE_RECIP_DEVICE,
                USB_REQ_GET_DESCRIPTOR, (USB_DESC_CONFIGURATION << 8) | 0, 0,
                cfg, cd.total_length, 1000);
            if (r >= 0) {
                usb_parse_configuration(dev, cfg, cd.total_length);
                if (dev->vendor == 0x12d1 && dev->product == 0x10b8) {
                    hid_log_hex("cfgdesc", 0, cfg, cd.total_length);
                }
            }
        }
    }
    int set_cfg_rc = usb_set_configuration(dev, 1);
    if (set_cfg_rc < 0) {
        usb_xhci_log("[usb] set configuration failed rc=%d\n", set_cfg_rc);
    }
    usb_xhci_log("[usb] device addr=%u vid=%04x pid=%04x class=%u if=%u\n",
           dev->address, dev->vendor, dev->product, dev->class,
           dev->num_interfaces);
    if (dev->class == USB_CLASS_HID) {
        usb_dispatch_hid(dev);
    } else if (dev->class == USB_CLASS_HUB) {
        (void)hub_probe(dev);
    } else if (dev->class == USB_CLASS_MASS_STORAGE) {
        (void)usb_storage_probe((xhci_t *)dev->hc, dev);
    }
    return 0;
}

/* ---- xHCI attach / control / interrupt ---------------------------------- */

static int xhci_attach(xhci_t *h, int port, int speed) {
    if (speed < 0) {
        return -1;
    }
    int slot_code = xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_ENABLE_SLOT));
    if (slot_code != CC_OK || h->cmd_slot == 0) {
        return -1;
    }
    h->slot = (u8)h->cmd_slot;
    h->port = (u8)port;
    h->speed = (u8)speed;
    h->mps0 = (speed == 3) ? 64 : 8;
    if (speed >= 4) {
        h->mps0 = 512;
    }
    h->devctx = dma_alloc(h->csz * 32u, 64, &h->devctx_phys);
    h->inctx = dma_alloc(h->csz * 33u, 64, &h->inctx_phys);
    h->ep0 = dma_alloc(RING_BYTES, RING_BYTES, &h->ep0_phys);
    h->ctrl = dma_alloc(1024, 64, &h->ctrl_phys);
    if (!h->devctx || !h->inctx || !h->ep0 || !h->ctrl) {
        return -1;
    }
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        xhci_int_t *ie = &h->ints[i];
        usb_xhci_memset(ie, 0, sizeof(*ie));
        ie->cycle = 1;
        ie->ring = dma_alloc(RING_BYTES, RING_BYTES, &ie->ring_phys);
        ie->data = dma_alloc(64, 64, &ie->data_phys);
        if (!ie->ring || !ie->data) {
            return -1;
        }
        usb_xhci_memset(ie->ring, 0, RING_BYTES);
        usb_xhci_memset(ie->data, 0, 64);
    }
    usb_xhci_memset(h->devctx, 0, h->csz * 32u);
    usb_xhci_memset(h->inctx, 0, h->csz * 33u);
    usb_xhci_memset(h->ctrl, 0, 1024);
    usb_xhci_memset(h->ep0, 0, RING_BYTES);
    h->ep0_enq = 0;
    h->ep0_cycle = 1;
    h->dcbaa[h->slot] = h->devctx_phys;
    u32 *icc = (u32 *)h->inctx;
    u32 *slot = (u32 *)(h->inctx + h->csz);
    u32 *ep = (u32 *)(h->inctx + h->csz * 2u);
    icc[1] = 3;
    slot[0] = ((u32)speed << 20) | (1u << 27);
    slot[1] = (u32)port << 16;
    ep[1] = (3u << 1) | (4u << 3) | ((u32)h->mps0 << 16);
    ep[2] = (u32)(h->ep0_phys | 1);
    ep[3] = (u32)(h->ep0_phys >> 32);
    ep[4] = 8;
    int addr_code = xhci_cmd(h, (u32)h->inctx_phys,
                             (u32)(h->inctx_phys >> 32), 0,
                             TRB_TYPE(TRB_ADDR_DEV) | ((u32)h->slot << 24));
    if (addr_code != CC_OK) {
        usb_xhci_log("[usb] %s address device failed code=%d\n", hc_name(h),
               addr_code);
        return -1;
    }
    dma_inval(h->devctx, h->csz * 32u);
    u32 *oslot = (u32 *)h->devctx;
    h->hw_addr = (u8)(oslot[3] & 0xffu);

    usb_xhci_device_t *ud = (usb_xhci_device_t *)usb_xhci_alloc(sizeof(*ud));
    if (!ud) {
        return -1;
    }
    ud->used = 1;
    ud->speed = ascii_speed((u8)speed);
    ud->port = (u8)port;
    ud->hc = h;
    usb_alloc_device(ud);
    g_active = h;
    int rc = usb_device_connected(ud);
    if (rc != 0 || (ud->address == 0 && ud->vendor == 0 &&
                    ud->product == 0 && ud->class == 0)) {
        return -1;
    }
    h->addr = ud->address;
    h->dev = 1;
    return 0;
}

static xhci_t *ctrl_for_addr(u8 addr) {
    for (int i = 0; i < 3; i++) {
        xhci_t *h = &g_hcs[i];
        if (!h->present) {
            continue;
        }
        for (int j = 0; j < h->naddr; j++) {
            if (h->addrs[j] == addr) {
                return h;
            }
        }
        if (h->addr == addr) {
            return h;
        }
    }
    return 0;
}

static void ep0_recover(xhci_t *h) {
    u32 slot = (u32)h->slot << 24;
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_STOP_EP) | slot | (1u << 16));
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_RESET_EP) | slot | (1u << 16));
    xhci_cmd(h, (u32)h->ep0_phys | 1, (u32)(h->ep0_phys >> 32), 0,
             TRB_TYPE(TRB_SET_DEQ) | slot | (1u << 16));
    usb_xhci_memset(h->ep0, 0, RING_BYTES);
    h->ep0_enq = 0;
    h->ep0_cycle = 1;
    h->xfer_done = 0;
    h->ctrl_data_trb = 0;
    h->ctrl_data_done = 0;
    h->ctrl_data_len = 0;
    events(h);
    h->xfer_done = 0;
}

static int xhci_control(xhci_t *h, urb_t *urb) {
    u8 setup[8];
    u32 len = urb->transfer_length;
    int in = (urb->request_type & 0x80) != 0;
    if (len > 1024) {
        return -1;
    }
    setup[0] = urb->request_type;
    setup[1] = urb->request;
    setup[2] = urb->value & 0xff;
    setup[3] = urb->value >> 8;
    setup[4] = urb->index & 0xff;
    setup[5] = urb->index >> 8;
    setup[6] = len & 0xff;
    setup[7] = len >> 8;
    u32 lo, hi;
    usb_xhci_memcpy(&lo, setup, 4);
    usb_xhci_memcpy(&hi, setup + 4, 4);
    if (len && !in && urb->transfer_buffer) {
        usb_xhci_memcpy(h->ctrl, urb->transfer_buffer, len);
    }
    h->xfer_done = 0;
    h->xfer_code = 0;
    h->xfer_planned = len;
    h->ctrl_data_trb = 0;
    h->ctrl_data_done = 0;
    h->ctrl_data_len = 0;
    h->ctrl_data_planned = len;
    ring_push(h->ep0, h->ep0_phys, &h->ep0_enq, &h->ep0_cycle, lo, hi, 8,
              TRB_TYPE(TRB_SETUP) | TRB_IDT |
                  (len ? (in ? TRB_TRT_IN : TRB_TRT_OUT) : 0));
    if (len) {
        u64 data_trb = ring_push(
            h->ep0, h->ep0_phys, &h->ep0_enq, &h->ep0_cycle,
            (u32)h->ctrl_phys, (u32)(h->ctrl_phys >> 32), len,
            TRB_TYPE(TRB_DATA) | TRB_IOC | TRB_ISP |
                (in ? TRB_DIR_IN : 0));
        h->ctrl_data_trb = data_trb;
    }
    u64 last = ring_push(h->ep0, h->ep0_phys, &h->ep0_enq, &h->ep0_cycle, 0,
                         0, 0,
                         TRB_TYPE(TRB_STATUS) | TRB_IOC |
                             ((len == 0 || !in) ? TRB_DIR_IN : 0));
    h->xfer_trb = last;
    doorbell(h, h->slot, 1);
    u32 t0 = sc_now_ms();
    u32 spins = 0;
    while (!h->xfer_done) {
        events(h);
        if (h->xfer_done) {
            break;
        }
        if (sc_elapsed_ms(t0, 100u) || ++spins > 100000u) {
            break;
        }
        sc_delay_us(100);
    }
    if (!h->xfer_done) {
        ep0_recover(h);
        return -1;
    }
    if (h->xfer_code != CC_OK && h->xfer_code != CC_SHORT) {
        ep0_recover(h);
        return -1;
    }
    if (in && len && urb->transfer_buffer) {
        /* Short packets report their length on the DATA TRB event; a full
         * chained transfer finishes on the STATUS TRB event. */
        u32 got = h->ctrl_data_done ? h->ctrl_data_len : 0;
        if (got > len) {
            got = len;
        }
        usb_xhci_memcpy(urb->transfer_buffer, h->ctrl, got);
        h->ctrl_data_trb = 0;
        return (int)got;
    }
    h->ctrl_data_trb = 0;
    return (int)len;
}

static void int_arm(xhci_t *h, xhci_int_t *ie) {
    ie->done = 0;
    ie->code = 0;
    ie->planned = ie->mps;
    ie->trb = ring_push(ie->ring, ie->ring_phys, &ie->enq, &ie->cycle,
                        (u32)ie->data_phys, (u32)(ie->data_phys >> 32),
                        ie->mps, TRB_TYPE(TRB_NORMAL) | TRB_ISP | TRB_IOC);
    ie->busy = 1;
    doorbell(h, h->slot, ie->dci);
}

static xhci_int_t *int_find(xhci_t *h, u8 ep) {
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        if (h->ints[i].open && h->ints[i].ep == ep) {
            return &h->ints[i];
        }
    }
    return 0;
}

static u8 int_interval_field(u8 speed, u8 binterval) {
    if (binterval == 0) {
        return 6;
    }
    if (speed >= 3) {
        /* High/SuperSpeed interrupt: 2^(bInterval-1) microframes. */
        u8 v = binterval > 16 ? 15 : (u8)(binterval - 1);
        return v;
    }
    /* Full/low-speed bInterval is in frames (1 ms).  Decode to the
     * 2^N * 125us xHCI Interval field, clamped to 1..64 ms. */
    u32 micro = (u32)binterval * 8u;
    u8 field = 3;
    while (field < 10 && (1u << (field + 1u)) <= micro) {
        field++;
    }
    /* YiYiYa sc8280xp.c keeps FS/LS interrupt endpoints at exp=6 (8 ms);
     * faster HID polling contends with display DMA on this SoC. */
    if (field < 6) {
        field = 6;
    }
    return field;
}

static void int_fill_ep(u32 *ep, xhci_int_t *ie) {
    ep[0] = (u32)(ie->interval ? ie->interval : 6u) << 16;
    ep[1] = (3u << 1) | (7u << 3) | ((u32)ie->mps << 16);
    ep[2] = (u32)(ie->ring_phys | 1);
    ep[3] = (u32)(ie->ring_phys >> 32);
    ep[4] = (u32)ie->mps | ((u32)ie->mps << 16);
}

static xhci_int_t *int_open(xhci_t *h, urb_t *urb) {
    usb_xhci_device_t *ud = usb_find_device(urb->device_address);
    if (!ud) {
        ud = usb_find_device(h->addr);
    }
    xhci_int_t *ie = int_find(h, urb->endpoint);
    if (ie) {
        return ie;
    }
    if (h->int_fail_tick != 0 &&
        sc_now_ms() - h->int_fail_tick < 250u) {
        return 0;
    }
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        if (!h->ints[i].open) {
            ie = &h->ints[i];
            break;
        }
    }
    if (!ie) {
        return 0;
    }
    u16 mps = 8;
    u8 binterval = 0;
    if (ud) {
        for (int i = 0; i < ud->num_endpoints; i++) {
            if (ud->ep[i].address == urb->endpoint) {
                mps = ud->ep[i].max_packet_size;
                binterval = ud->ep[i].interval;
                break;
            }
        }
    }
    if (mps == 0 || mps > 64) {
        mps = 8;
    }
    ie->ep = urb->endpoint;
    ie->dci = (u8)((urb->endpoint & 0x0f) * 2 + 1);
    ie->mps = mps;
    ie->interval = int_interval_field(h->speed, binterval);
    ie->enq = 0;
    ie->cycle = 1;
    ie->done = 0;
    ie->busy = 0;
    ie->need_reset = 0;
    usb_xhci_memset(ie->ring, 0, RING_BYTES);
    usb_xhci_memset(ie->data, 0, 64);

    usb_xhci_memset(h->inctx, 0, h->csz * 33u);
    u32 *icc = (u32 *)h->inctx;
    u32 maxdci = 1;
    /* YiYiYa duck/modules/usb/sc8280xp.c: Configure Endpoint replaces the
     * endpoint configuration, so every already-open endpoint must be in the
     * Add Context flags as well.  Leaving ep83 (dci7) out when ep81 (dci3)
     * was added deleted the touchpad endpoint from the slot. */
    icc[1] = 1;
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        if (h->ints[i].open) {
            icc[1] |= 1u << h->ints[i].dci;
            if (h->ints[i].dci > maxdci) {
                maxdci = h->ints[i].dci;
            }
        }
    }
    icc[1] |= 1u << ie->dci;
    if (ie->dci > maxdci) {
        maxdci = ie->dci;
    }
    u32 *slot = (u32 *)(h->inctx + h->csz);
    slot[0] = ((u32)h->speed << 20) | (maxdci << 27);
    slot[1] = (u32)h->port << 16;
    slot[3] = (u32)(h->hw_addr ? h->hw_addr : h->addr) | (2u << 27);
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        if (!h->ints[i].open) {
            continue;
        }
        u32 *ep = (u32 *)(h->inctx + h->csz * (1u + h->ints[i].dci));
        int_fill_ep(ep, &h->ints[i]);
    }
    u32 *ep = (u32 *)(h->inctx + h->csz * (1u + ie->dci));
    int_fill_ep(ep, ie);
    int code = xhci_cmd(h, (u32)h->inctx_phys, (u32)(h->inctx_phys >> 32), 0,
                        TRB_TYPE(TRB_CONFIG_EP) | ((u32)h->slot << 24));
    if (code != CC_OK) {
        usb_xhci_log("[usb] int cfg failed ep=%02x dci=%u mps=%u code=%d\n",
                     ie->ep, ie->dci, mps, code);
        h->int_fail_tick = sc_now_ms();
        return 0;
    }
    ie->open = 1;
    h->int_fail_tick = 0;
    h->xfer_done = 0;
    /* Configure Endpoint resets the dequeue/write-back state of the endpoints
     * listed in the Add Context flags.  Re-ring the doorbell of any endpoint
     * that was already armed before this command so its pending TRB starts
     * again (ep83 was otherwise left running-but-never-polled). */
    for (int i = 0; i < XHCI_MAX_INT; i++) {
        if (h->ints[i].open && h->ints[i].busy) {
            doorbell(h, h->slot, h->ints[i].dci);
        }
    }
    usb_xhci_log("[usb] int open ep=%02x dci=%u mps=%u bi=%u ival=%u "
                 "speed=%u\n",
                 ie->ep, ie->dci, ie->mps, binterval, ie->interval, h->speed);
    dma_inval(h->devctx, h->csz * 32u);
    return ie;
}

static void int_recover(xhci_t *h, xhci_int_t *ie) {
    u32 dci = ie->dci;
    g_int_recovers++;
    u32 slot = (u32)h->slot << 24;
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_STOP_EP) | slot | (dci << 16));
    xhci_cmd(h, 0, 0, 0, TRB_TYPE(TRB_RESET_EP) | slot | (dci << 16));
    xhci_cmd(h, (u32)ie->ring_phys | 1, (u32)(ie->ring_phys >> 32), 0,
             TRB_TYPE(TRB_SET_DEQ) | slot | (dci << 16));
    usb_xhci_memset(ie->ring, 0, RING_BYTES);
    ie->enq = 0;
    ie->cycle = 1;
    ie->busy = 0;
    ie->done = 0;
    ie->need_reset = 0;
    events(h);
    ie->done = 0;
    int_arm(h, ie);
}

static void port_health(xhci_t *h) {
    u32 sc = rd(h->op + OP_PORTSC(h->port));
    u32 pls = (sc >> 5) & 0xfu;
    if (!(sc & PORT_CCS) || (pls != 1 && pls != 2 && pls != 3)) {
        return;
    }
    wr(h->op + OP_PORTSC(h->port), (sc & PORT_RW) | (1u << 16));
}

static int int_poll(xhci_t *h, xhci_int_t *ie, u8 *buf, u32 len) {
    port_health(h);
    events(h);
    if (!ie->done) {
        if (ie->need_reset) {
            int_recover(h, ie);
            return 0;
        }
        if (!ie->busy) {
            int_arm(h, ie);
        }
        return 0;
    }
    ie->done = 0;
    ie->busy = 0;
    if (ie->code != CC_OK && ie->code != CC_SHORT &&
        ie->code != CC_STOPPED && ie->code != CC_STOPPED_LEN) {
        if (ie->err_log++ < 4) {
            usb_xhci_log("[usb] int err ep=%02x code=%u len=%u\n",
                         ie->ep, ie->code, ie->len);
        }
        ie->need_reset = 1;
        int_recover(h, ie);
        return 0;
    }
    ie->ok_count++;
    u32 n = ie->len > len ? len : ie->len;
    if (n && buf) {
        dma_inval(ie->data, n);
        usb_xhci_memcpy(buf, ie->data, n);
    }
    int_arm(h, ie);
    return (int)n;
}

void usb_xhci_hid_mouse_debug(unsigned long *ep, unsigned long *flags,
                              unsigned long *edeq, unsigned long *trb,
                              unsigned long *ctx) {
    if (ep) *ep = 0;
    if (flags) *flags = 0;
    if (edeq) *edeq = 0;
    if (trb) *trb = 0;
    if (ctx) *ctx = 0;
    hid_dev_t *hd = 0;
    for (int i = 0; i < 4; i++) {
        if (g_hids[i].used && g_hids[i].kind == 2 && g_hids[i].dev) {
            hd = &g_hids[i];
            break;
        }
    }
    if (!hd) {
        return;
    }
    xhci_t *h = (xhci_t *)hd->dev->hc;
    if (!h) {
        return;
    }
    xhci_int_t *ie = int_find(h, hd->endpoint_in);
    if (ep) *ep = hd->endpoint_in;
    if (!ie) {
        return;
    }
    u32 *oep = (u32 *)(h->devctx + h->csz * ie->dci);
    dma_inval(oep, 32);
    if (flags) {
        *flags = (unsigned long)ie->open |
                 ((unsigned long)ie->busy << 1) |
                 ((unsigned long)ie->done << 2) |
                 ((unsigned long)ie->need_reset << 3) |
                 ((unsigned long)ie->code << 8);
    }
    if (edeq) *edeq = (unsigned long)(oep[2] & ~0xfu);
    if (trb) *trb = (unsigned long)((u32)ie->trb & ~0xfu);
    if (ctx) *ctx = (unsigned long)oep[0];
}

/* Fallback used when an interrupt endpoint cannot be configured (for
 * example a second endpoint on a shared slot): poll HID GET_REPORT(Input)
 * over EP0.  Rate-limited so a failing device cannot stall the input poll. */
static int int_get_report(xhci_t *h, urb_t *urb) {
    u32 now = sc_now_ms();
    if (h->int_gr_next != 0 && now < h->int_gr_next) {
        return -1;
    }
    h->int_gr_next = now + 20;
    urb_t c;
    usb_xhci_memset(&c, 0, sizeof(c));
    c.device_address = urb->device_address;
    c.endpoint = 0;
    c.request_type = 0xA1;
    c.request = 0x01;
    c.value = 0x0100;
    c.index = 0;
    c.transfer_buffer = urb->transfer_buffer;
    c.transfer_length = urb->transfer_length;
    int ret = xhci_control(h, &c);
    if (ret <= 0) {
        h->int_gr_next = now + 200;
    }
    return ret;
}

static int submit_urb(urb_t *urb) {
    if (!urb) {
        return -1;
    }
    if (!g_ready) {
        return -1;
    }
    if (urb->request == USB_REQ_SET_ADDRESS &&
        (urb->request_type & USB_REQ_TYPE_MASK) == USB_REQ_TYPE_STANDARD) {
        if (g_active) {
            g_active->addr = (u8)urb->value;
            if (g_active->naddr < (int)sizeof(g_active->addrs)) {
                g_active->addrs[g_active->naddr++] = (u8)urb->value;
            }
        }
        return 0;
    }
    xhci_t *tgt = ctrl_for_addr(urb->device_address);
    if (!tgt) {
        tgt = g_active;
    }
    if (!tgt) {
        return -1;
    }
    if ((urb->endpoint & 0x7f) == 0) {
        return xhci_control(tgt, urb);
    }
    xhci_int_t *ie = int_find(tgt, urb->endpoint);
    if (!ie) {
        ie = int_open(tgt, urb);
    }
    if (!ie) {
        static int fallback_log;
        if (fallback_log++ < 8) {
            usb_xhci_log("[usb] int fallback ep=%02x addr=%u\n",
                         urb->endpoint, urb->device_address);
        }
        return int_get_report(tgt, urb);
    }
    return int_poll(tgt, ie, urb->transfer_buffer, urb->transfer_length);
}

/* ---- controller bring-up ------------------------------------------------- */

static void scan_controller(xhci_t *h) {
    if (!h->present) {
        return;
    }
    static u8 port_logged[3][9];
    static u32 port_retry[3][9];
    u32 now = sc_now_ms();
    for (int p = 1; p <= (int)h->maxports && p < 9; p++) {
        u32 sc = rd(h->op + OP_PORTSC(p));
        int id = h->id >= 0 && h->id < 3 ? h->id : 0;
        if ((sc & PORT_CCS) && !(port_logged[id][p] & 2u)) {
            port_logged[id][p] |= 2u;
            usb_xhci_log("[usb] %s port%d connected sc=%08x\n",
                         hc_name(h), p, sc);
        }
        if (h->dev) {
            continue;
        }
        if (!(sc & PORT_CCS)) {
            continue;
        }
        if (port_retry[id][p] != 0 && now < port_retry[id][p]) {
            continue;
        }
        if (sc & PORT_CSC) {
            wr(h->op + OP_PORTSC(p), (sc & PORT_RW) | PORT_CSC);
        }
        int speed = port_reset(h, p);
        if (speed < 0) {
            port_retry[id][p] = now + 500u;
            if (!(port_logged[id][p] & 4u)) {
                port_logged[id][p] |= 4u;
                usb_xhci_log("[usb] %s port%d reset failed sc=%08x\n",
                             hc_name(h), p, rd(h->op + OP_PORTSC(p)));
            }
            continue;
        }
        int rc = xhci_attach(h, p, speed);
        if (rc == 0) {
            usb_xhci_log("[usb] %s port%d attached\n", hc_name(h), p);
        } else {
            port_retry[id][p] = now + 500u;
            if (!(port_logged[id][p] & 8u)) {
                port_logged[id][p] |= 8u;
                usb_xhci_log("[usb] %s port%d attach failed rc=%d\n",
                             hc_name(h), p, rc);
            }
        }
    }
}

int usb_xhci_init(unsigned int controller_mask) {
    if (g_inited) {
        return g_ready ? 0 : -1;
    }
    g_controller_mask = controller_mask;
    usb_xhci_log("[usb] init mask=0x%x order=hc2,hc0,hc1\n", controller_mask);
    if (dma_init() != 0) {
        return -1;
    }
    const int order[3] = {2, 0, 1};
    for (int i = 0; i < 3; i++) {
        int id = order[i];
        if (!(controller_mask & (1u << id))) {
            xhci_t *h = &g_hcs[id];
            usb_xhci_memset(h, 0, sizeof(*h));
            h->id = id;
            continue;
        }
        if (xhci_init(&g_hcs[id], id, g_hc_base[id]) == 0) {
            usb_xhci_log("[usb] %s present ports=%u\n", hc_name(&g_hcs[id]),
                   g_hcs[id].maxports);
        } else {
            usb_xhci_memset(&g_hcs[id], 0, sizeof(g_hcs[id]));
            g_hcs[id].id = id;
            usb_xhci_log("[usb] %s absent\n", id == 0 ? "hc0" : (id == 1 ? "hc1" : "hc2"));
        }
    }
    g_ready = 1;
    g_inited = 1;
    u32 t0 = sc_now_ms();
    for (int round = 0; round < 40; round++) {
        for (int i = 0; i < 3; i++) {
            int id = order[i];
            if (!(controller_mask & (1u << id)) || !g_hcs[id].present) {
                continue;
            }
            scan_controller(&g_hcs[id]);
        }
        int storage_mask = (controller_mask & (USB_XHCI_HC0_BIT | USB_XHCI_HC1_BIT));
        if (storage_mask && storage_online_count() > 0 &&
            (!(controller_mask & USB_XHCI_HC2_BIT) ||
             (g_hcs[2].dev && g_keyboard_ready + g_mouse_ready > 0))) {
            break;
        }
        if (!storage_mask && g_keyboard_ready + g_mouse_ready > 0) {
            break;
        }
        if (!storage_mask && g_hcs[2].dev && round >= 5) {
            break;
        }
        if (sc_elapsed_ms(t0, 2500u)) {
            break;
        }
        sc_delay_us(50000);
    }
    usb_xhci_log("[usb] init done storage=%d kbd=%d mouse=%d\n",
           storage_online_count(), g_keyboard_ready, g_mouse_ready);
    return 0;
}

int usb_xhci_ready(void) {
    return g_ready;
}

void usb_xhci_poll(void) {
    /* Periodic hotplug scan for controllers that still have no device (for
     * example a keyboard cover hub that finishes powering up after boot).
     * Matches YiYiYa sc8280xp.c usb_host_poll(), throttled to 100 ms. */
    if (!g_ready || !g_inited) {
        return;
    }
    static u32 last_poll;
    u32 now = sc_now_ms();
    if (last_poll != 0 && now >= last_poll && now - last_poll < 100u) {
        return;
    }
    last_poll = now ? now : 1u;
    static const int order[3] = {2, 0, 1};
    for (int i = 0; i < 3; i++) {
        int id = order[i];
        xhci_t *h = &g_hcs[id];
        if (!(g_controller_mask & (1u << id)) || !h->present) {
            continue;
        }
        if (h->dev) {
            if (controller_has_storage(h) && h->port > 0) {
                u32 sc = rd(h->op + OP_PORTSC(h->port));
                if (!(sc & PORT_CCS)) {
                    usb_xhci_log("[usb] %s port%u disconnect sc=%08x\n",
                                 hc_name(h), h->port, sc);
                    xhci_detach_device(h);
                    storage_port_lost(h);
                }
            }
            continue;
        }
        scan_controller(h);
    }
    usb_storage_poll();
}
