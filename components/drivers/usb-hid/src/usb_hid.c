/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 USB HID driver for BCM2837 / QEMU raspi3b.
 *
 * Ported/adapted from YiYiYa duck/modules/usb (dwc2.c, usb.c, hub.c, hid.c,
 * usb_keyboard.c, usb_mouse.c): the DWC2 control/bulk/interrupt transfer
 * sequence, hub class requests and Boot HID report parsing are preserved,
 * while kernel kmalloc/device calls are replaced by static EL0 storage,
 * mk_map_device(), mk_phys() and cache maintenance syscalls.
 *
 * The driver is linked into the xserver process through the input.v1 direct
 * binding.  It polls the root port, enumerates the QEMU usb-hub and its
 * usb-kbd/usb-mouse children, and exposes a small queued event API.
 */

#include "usb_hid.h"

#include "mk.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char i8;

#define DWC2_BASE_PA 0x3F980000UL
#define DWC2_MMIO_SIZE 0x1000UL
#define DWC2_DMA_ALIAS 0xC0000000UL

/* Core registers */
#define GOTGCTL 0x000U
#define GAHBCFG 0x008U
#define GUSBCFG 0x00CU
#define GRSTCTL 0x010U
#define GINTSTS 0x014U
#define GINTMSK 0x018U
#define GRXFSIZ 0x024U
#define GNPTXFSIZ 0x028U
#define HPTXFSIZ 0x100U
#define HCFG 0x400U
#define HFIR 0x404U
#define HPRT0 0x440U
#define HCCHAR 0x500U
#define HCINT 0x508U
#define HCINTMSK 0x50CU
#define HCTSIZ 0x510U
#define HCDMA 0x514U

/* GUSBCFG / GRSTCTL / GAHBCFG */
#define GUSBCFG_FORCEHOSTMODE (1U << 29)
#define GUSBCFG_PHYIF8 (1U << 15)
#define GUSBCFG_ULPI (1U << 14)
#define GUSBCFG_TOUTCAL (0x7U << 0)
#define GRSTCTL_AHBIDLE (1U << 31)
#define GRSTCTL_TXFFLSH (1U << 5)
#define GRSTCTL_RXFFLSH (1U << 4)
#define GRSTCTL_CSFTRST (1U << 0)
#define GAHBCFG_GINT (1U << 0)

/* HPRT0 */
#define HPRT0_CONNSTS (1U << 0)
#define HPRT0_CONNDET (1U << 1)
#define HPRT0_ENA (1U << 2)
#define HPRT0_ENACHG (1U << 3)
#define HPRT0_OVRCURRCHG (1U << 5)
#define HPRT0_RST (1U << 8)
#define HPRT0_PWR (1U << 12)
#define HPRT0_SPD_MASK (3U << 17)
#define HPRT0_SPD_SHIFT 17

/* HCCHAR / HCTSIZ / HCINT */
#define HCCHAR_CHENA (1U << 31)
#define HCCHAR_CHDIS (1U << 30)
#define HCCHAR_DEVADDR_SHIFT 22
#define HCCHAR_EPTYPE_SHIFT 18
#define HCCHAR_LSPDDEV (1U << 17)
#define HCCHAR_EPDIR (1U << 15)
#define HCCHAR_EPNUM_SHIFT 11
#define HCCHAR_MPS_MASK 0x7FFU

#define TSIZ_PKTCNT_SHIFT 19
#define TSIZ_PID_SHIFT 29
#define TSIZ_PID_DATA0 0U
#define TSIZ_PID_DATA1 2U
#define TSIZ_PID_SETUP 3U

#define HCINT_XFERCOMPL (1U << 0)
#define HCINT_CHHLTD (1U << 1)
#define HCINT_AHBERR (1U << 2)
#define HCINT_STALL (1U << 3)
#define HCINT_NAK (1U << 4)
#define HCINT_TXERR (1U << 7)
#define HCINT_FRMOR (1U << 9)
#define HCINT_CLEAR_MASK 0x7FFU

#define USB_SPEED_LOW 0U
#define USB_SPEED_FULL 1U
#define USB_SPEED_HIGH 2U

#define USB_EP_CONTROL 0U
#define USB_EP_BULK 2U
#define USB_EP_INTERRUPT 3U

#define USB_DIR_IN 0x80U
#define USB_REQ_GET_STATUS 0x00U
#define USB_REQ_CLEAR_FEATURE 0x01U
#define USB_REQ_SET_FEATURE 0x03U
#define USB_REQ_SET_ADDRESS 0x05U
#define USB_REQ_GET_DESCRIPTOR 0x06U
#define USB_REQ_SET_CONFIGURATION 0x09U
#define USB_DESC_DEVICE 0x01U
#define USB_DESC_CONFIGURATION 0x02U
#define USB_DESC_INTERFACE 0x04U
#define USB_DESC_ENDPOINT 0x05U
#define USB_DESC_HUB 0x29U

#define USB_CLASS_HID 0x03U
#define USB_CLASS_HUB 0x09U
#define USB_HID_SET_IDLE 0x0AU
#define USB_HID_SET_PROTOCOL 0x0BU

#define HUB_FEATURE_PORT_RESET 0x04U
#define HUB_FEATURE_PORT_POWER 0x08U
#define HUB_FEATURE_C_PORT_CONNECTION 0x10U
#define HUB_FEATURE_C_PORT_RESET 0x14U
#define USB_PORT_CONNECTION 0x0001U
#define USB_PORT_ENABLE 0x0002U
#define USB_PORT_LOW_SPEED 0x0200U
#define USB_PORT_HIGH_SPEED 0x0400U

#define MAX_USB_DEVICES 8
#define MAX_HUB_PORTS 8
#define HID_KEY_QUEUE 64
#define HID_REPORT_MAX 64

#define XFER_NAK (-11)
#define XFER_ERR (-1)

typedef struct {
    u8 used;
    u8 addr;
    u8 speed;
    u8 parent;
    u8 port;
    u16 vid;
    u16 pid;
    u8 cls;
    u8 sub;
    u8 proto;
    u8 ep0_mps;
    u8 hid_iface;
    u8 hid_cls;
    u8 hid_sub;
    u8 hid_proto;
    u8 ep_in;
    u16 ep_mps;
    u8 hid_kind; /* 0 none, 1 keyboard, 2 mouse */
    u8 prev_mods;
    u8 prev_keys[6];
    u8 prev_buttons;
    u8 report[HID_REPORT_MAX];
    u8 is_hub;
    u8 hub_parent;
    u8 num_ports;
    u8 child_addr[MAX_HUB_PORTS];
} usb_dev_t;

static volatile u32 *g_regs;
static unsigned char g_dma[4096] __attribute__((aligned(4096)));
static u32 g_dma_pa;
static u32 g_dma_bus;
static usb_dev_t g_devs[MAX_USB_DEVICES];
static u8 g_next_addr = 1;
static u8 g_hub_index = 0xFF;
static int g_inited;
static int g_hid_ready;
static int g_keyboard_ready;
static int g_mouse_ready;
static oa_input_event_t g_events[HID_KEY_QUEUE];
static u32 g_ev_head;
static u32 g_ev_tail;

static inline void barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void delay_loops(u32 loops) {
    for (volatile u32 i = 0; i < loops; i++) {
        __asm__ volatile("nop");
    }
}

static u32 rr(u32 off) {
    return g_regs[off / 4];
}

static void wr(u32 off, u32 value) {
    g_regs[off / 4] = value;
    barrier();
}

static void log_text(const char *text) {
    mk_console_puts(text);
}

static void log_u32(const char *prefix, u32 value) {
    char buf[64];
    int n = 0;
    while (prefix[n] && n < 48) {
        buf[n] = prefix[n];
        n++;
    }
    char tmp[16];
    int t = 0;
    if (value == 0) {
        tmp[t++] = '0';
    } else {
        while (value > 0 && t < 15) {
            tmp[t++] = (char)('0' + value % 10);
            value /= 10;
        }
    }
    while (t > 0 && n < 62) {
        buf[n++] = tmp[--t];
    }
    buf[n++] = '\n';
    buf[n] = 0;
    mk_console_puts(buf);
}

static void event_push(const oa_input_event_t *ev) {
    u32 next = (g_ev_head + 1) % HID_KEY_QUEUE;
    if (next == g_ev_tail) {
        g_ev_tail = (g_ev_tail + 1) % HID_KEY_QUEUE;
    }
    g_events[g_ev_head] = *ev;
    g_ev_head = next;
}

static int dma_setup(const void *src, u32 len) {
    if (len > sizeof(g_dma)) {
        return -22;
    }
    if (src && len > 0) {
        memcpy(g_dma, src, len);
    }
    unsigned long pad = ((unsigned long)len + 63UL) & ~63UL;
    if (pad == 0) {
        pad = 64;
    }
    if (pad > sizeof(g_dma)) {
        pad = sizeof(g_dma);
    }
    return mk_cache_flush((unsigned long)g_dma, pad) == 0 ? 0 : -1;
}

static void dma_finish(void *dst, u32 len) {
    unsigned long pad = ((unsigned long)len + 63UL) & ~63UL;
    if (pad == 0) {
        pad = 64;
    }
    if (pad > sizeof(g_dma)) {
        pad = sizeof(g_dma);
    }
    (void)mk_cache_flush((unsigned long)g_dma, pad);
    if (dst && len > 0) {
        memcpy(dst, g_dma, len);
    }
}

static int dwc2_xfer(u8 addr, u8 epnum, u8 ep_dir_in, u8 ep_type,
                     u8 speed_low, u16 mps, u32 pid, const void *out,
                     void *in, u32 len, u32 *actual) {
    if (actual) {
        *actual = 0;
    }
    if (!g_regs || mps == 0) {
        return XFER_ERR;
    }
    if (len > sizeof(g_dma)) {
        return XFER_ERR;
    }
    if (dma_setup(out, len) != 0) {
        return XFER_ERR;
    }
    u32 pkt_count = len == 0 ? 1U : (len + mps - 1U) / mps;
    if (pkt_count > 0x3FFU) {
        pkt_count = 0x3FFU;
    }
    wr(HCINT, HCINT_CLEAR_MASK);
    wr(HCTSIZ, (len & 0x7FFFFU) | (pkt_count << TSIZ_PKTCNT_SHIFT) |
                   ((pid & 3U) << TSIZ_PID_SHIFT));
    wr(HCDMA, len > 0 ? g_dma_bus : 0);
    u32 hcchar = (u32)(mps & HCCHAR_MPS_MASK) |
                 ((u32)(epnum & 0xF) << HCCHAR_EPNUM_SHIFT) |
                 (ep_dir_in ? HCCHAR_EPDIR : 0) |
                 (speed_low ? HCCHAR_LSPDDEV : 0) |
                 ((u32)(ep_type & 3) << HCCHAR_EPTYPE_SHIFT) |
                 ((u32)(addr & 0x7F) << HCCHAR_DEVADDR_SHIFT);
    wr(HCCHAR, hcchar | HCCHAR_CHENA);

    u32 hcint = 0;
    for (u32 guard = 0; guard < 2000000U; guard++) {
        hcint = rr(HCINT);
        if (hcint & (HCINT_CHHLTD | HCINT_STALL | HCINT_TXERR |
                     HCINT_AHBERR | HCINT_FRMOR)) {
            break;
        }
    }
    if ((hcint & HCINT_CHHLTD) == 0) {
        wr(HCCHAR, HCCHAR_CHDIS);
        wr(HCINT, HCINT_CLEAR_MASK);
        return XFER_ERR;
    }
    /* dcache may hold stale data for the DMA buffer on real hardware. */
    u32 remain = rr(HCTSIZ) & 0x7FFFFU;
    wr(HCINT, HCINT_CLEAR_MASK);
    wr(HCCHAR, 0);
    if (hcint & (HCINT_STALL | HCINT_TXERR | HCINT_AHBERR | HCINT_FRMOR)) {
        return XFER_ERR;
    }
    if (hcint & HCINT_NAK) {
        return XFER_NAK;
    }
    u32 got = len >= remain ? len - remain : 0;
    if (in) {
        dma_finish(in, got);
    } else {
        dma_finish(0, 0);
    }
    if (actual) {
        *actual = got;
    }
    return (int)got;
}

static int ctrl_transfer(usb_dev_t *dev, u8 addr, u8 bmRequestType,
                         u8 bRequest, u16 wValue, u16 wIndex, void *data,
                         u16 len, u16 *actual_out) {
    u8 setup[8];
    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (u8)(wValue & 0xFF);
    setup[3] = (u8)(wValue >> 8);
    setup[4] = (u8)(wIndex & 0xFF);
    setup[5] = (u8)(wIndex >> 8);
    setup[6] = (u8)(len & 0xFF);
    setup[7] = (u8)(len >> 8);
    u8 low = dev ? (dev->speed == USB_SPEED_LOW) : 0;
    u16 mps = dev ? dev->ep0_mps : 8;
    u8 dir_in = (bmRequestType & USB_DIR_IN) ? 1 : 0;
    u32 actual = 0;
    int rc = dwc2_xfer(addr, 0, 0, USB_EP_CONTROL, low, mps, TSIZ_PID_SETUP,
                       setup, 0, sizeof(setup), &actual);
    if (rc < 0) {
        return rc;
    }
    u32 data_actual = 0;
    if (len > 0) {
        if (dir_in) {
            rc = dwc2_xfer(addr, 0, 1, USB_EP_CONTROL, low, mps,
                           TSIZ_PID_DATA1, 0, data, len, &data_actual);
        } else {
            rc = dwc2_xfer(addr, 0, 0, USB_EP_CONTROL, low, mps,
                           TSIZ_PID_DATA1, data, 0, len, &data_actual);
        }
        if (rc < 0) {
            return rc;
        }
        if (dir_in) {
            (void)dma_finish(data, data_actual);
        }
    }
    u8 status_in = dir_in ? 0 : 1;
    rc = dwc2_xfer(addr, 0, status_in, USB_EP_CONTROL, low, mps,
                   TSIZ_PID_DATA1, 0, 0, 0, &actual);
    if (rc < 0) {
        return rc;
    }
    if (actual_out) {
        *actual_out = (u16)(dir_in ? data_actual : 0);
    }
    return (int)(dir_in ? data_actual : 0);
}

static int usb_control(usb_dev_t *dev, u8 addr, u8 type, u8 req, u16 value,
                       u16 index, void *data, u16 len, u16 *actual) {
    return ctrl_transfer(dev, addr, type, req, value, index, data, len,
                         actual);
}

static int get_descriptor(usb_dev_t *dev, u8 addr, u8 type, u8 index,
                          void *data, u16 len) {
    u16 value = (u16)((type << 8) | index);
    return usb_control(dev, addr,
                       USB_DIR_IN | 0x00, USB_REQ_GET_DESCRIPTOR, value, 0,
                       data, len, 0);
}

static int set_address(usb_dev_t *dev, u8 address) {
    int rc = usb_control(dev, 0, 0x00, USB_REQ_SET_ADDRESS, address, 0, 0, 0,
                         0);
    if (rc >= 0) {
        delay_loops(50000);
        dev->addr = address;
    }
    return rc;
}

static int usb_set_configuration(usb_dev_t *dev, u8 cfg) {
    return usb_control(dev, dev->addr, 0x00, USB_REQ_SET_CONFIGURATION, cfg,
                       0, 0, 0, 0);
}

static int hid_set_protocol(usb_dev_t *dev, u8 interface, u8 protocol) {
    return usb_control(dev, dev->addr, 0x21, USB_HID_SET_PROTOCOL, protocol,
                       interface, 0, 0, 0);
}

static int hid_set_idle(usb_dev_t *dev, u8 interface, u8 duration) {
    return usb_control(dev, dev->addr, 0x21, USB_HID_SET_IDLE,
                       (u16)(duration << 8), interface, 0, 0, 0);
}

static int hub_port_status(usb_dev_t *dev, u8 port, u32 *status) {
    u8 buf[4] = {0, 0, 0, 0};
    u16 actual = 0;
    int rc = usb_control(dev, dev->addr, 0xA3, USB_REQ_GET_STATUS, 0, port,
                         buf, 4, &actual);
    if (rc < 0) {
        return rc;
    }
    *status = (u32)buf[0] | ((u32)buf[1] << 8) | ((u32)buf[2] << 16) |
              ((u32)buf[3] << 24);
    return 0;
}

static int hub_set_port_feature(usb_dev_t *dev, u8 port, u8 feature) {
    return usb_control(dev, dev->addr, 0x23, USB_REQ_SET_FEATURE, feature,
                       port, 0, 0, 0);
}

static int hub_clear_port_feature(usb_dev_t *dev, u8 port, u8 feature) {
    return usb_control(dev, dev->addr, 0x23, USB_REQ_CLEAR_FEATURE, feature,
                       port, 0, 0, 0);
}

static u16 hid_usage_to_code(u8 usage, u8 mods) {
    u8 shift = (mods & 0x22U) != 0;
    u8 caps = (mods & 0x02U) != 0;
    if (usage >= 0x04 && usage <= 0x1D) {
        char ch = (char)('a' + (usage - 0x04));
        if (shift ^ caps) {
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
        case 0x4F: return 0x4D; /* Right */
        case 0x50: return 0x4B; /* Left */
        case 0x51: return 0x50; /* Down */
        case 0x52: return 0x48; /* Up */
        case 0x49: return 0x52; /* Insert */
        case 0x4A: return 0x47; /* Home */
        case 0x4B: return 0x49; /* Page up */
        case 0x4C: return 0x53; /* Delete */
        case 0x4D: return 0x4F; /* End */
        case 0x4E: return 0x51; /* Page down */
        default: return (u16)usage;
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

static void push_key_event(u16 code, u8 pressed) {
    if (code == 0) {
        return;
    }
    oa_input_event_t ev;
    ev.type = OA_INPUT_EVENT_KEY;
    ev.code = code;
    ev.value = pressed ? 1 : 0;
    ev.x = 0;
    ev.y = 0;
    ev.wheel = 0;
    event_push(&ev);
}

static void keyboard_report(usb_dev_t *dev, const u8 *data, u32 len) {
    if (len < 3) {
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
        int was = (dev->prev_mods >> i) & 1;
        int now = (mods >> i) & 1;
        if (was != now) {
            push_key_event(mod_codes[i], (u8)now);
        }
    }
    for (int i = 0; i < 6; i++) {
        u8 old = dev->prev_keys[i];
        if (old && !key_in_list(keys, old)) {
            push_key_event(hid_usage_to_code(old, mods), 0);
        }
    }
    for (int i = 0; i < 6; i++) {
        u8 nw = keys[i];
        if (nw && !key_in_list(dev->prev_keys, nw)) {
            push_key_event(hid_usage_to_code(nw, mods), 1);
        }
    }
    dev->prev_mods = mods;
    memcpy(dev->prev_keys, keys, sizeof(keys));
}

static void mouse_report(usb_dev_t *dev, const u8 *data, u32 len) {
    if (len < 3) {
        return;
    }
    i8 dx = (i8)data[1];
    i8 dy = (i8)data[2];
    i8 wheel = len > 3 ? (i8)data[3] : 0;
    u8 buttons = data[0];
    if (buttons == 0 && dev->prev_buttons == 0 && dx == 0 && dy == 0 &&
        wheel == 0) {
        return;
    }
    dev->prev_buttons = buttons;
    oa_input_event_t ev;
    ev.type = OA_INPUT_EVENT_MOUSE;
    ev.code = 0;
    ev.value = (int)buttons;
    ev.x = (int)dx;
    ev.y = (int)dy;
    ev.wheel = (int)wheel;
    event_push(&ev);
}

static void hid_probe(usb_dev_t *dev) {
    if (dev->hid_cls != USB_CLASS_HID) {
        return;
    }
    u8 boot_kbd = dev->hid_sub == 1U && dev->hid_proto == 1U;
    u8 boot_mouse = dev->hid_sub == 1U && dev->hid_proto == 2U;
    u8 kind = 0;
    if (boot_kbd) {
        kind = 1;
    } else if (boot_mouse) {
        kind = 2;
    } else {
        /* Non-boot HID: read the report descriptor and inspect the first
         * Application collection usage page/usage (Generic Desktop Keyboard
         * 0x06 / Mouse 0x02), matching duck/modules/usb/hid.c. */
        u8 desc[128];
        u16 actual = 0;
        int rc = usb_control(dev, dev->addr,
                             0x81, USB_REQ_GET_DESCRIPTOR, 0x2200, dev->hid_iface,
                             desc, sizeof(desc), &actual);
        if (rc > 0) {
            u8 page = 0;
            u8 usage = 0;
            u32 pos = 0;
            u32 n = (u32)rc;
            while (pos < n) {
                u8 prefix = desc[pos];
                if (prefix == 0) {
                    break;
                }
                u8 size = prefix & 3U;
                u8 type = (prefix >> 2) & 3U;
                u8 tag = (prefix >> 4) & 0x0FU;
                u32 value = 0;
                for (u8 i = 0; i < size && pos + 1 + i < n; i++) {
                    value |= (u32)desc[pos + 1 + i] << (8 * i);
                }
                if (type == 1 && tag == 0) {
                    page = (u8)value;
                } else if (type == 2 && tag == 0 && usage == 0) {
                    usage = (u8)value;
                }
                pos += 1U + size;
            }
            if (page == 0x01 && usage == 0x06) {
                kind = 1;
            } else if (page == 0x01 && usage == 0x02) {
                kind = 2;
            }
        }
    }
    if (kind == 0 || dev->ep_in == 0) {
        log_text("[usb-hid] unsupported HID interface\n");
        return;
    }
    if (kind == 1) {
        (void)hid_set_protocol(dev, dev->hid_iface, 0);
    } else if (boot_mouse) {
        (void)hid_set_protocol(dev, dev->hid_iface, 0);
    }
    (void)hid_set_idle(dev, dev->hid_iface, 0);
    dev->hid_kind = kind;
    if (kind == 1) {
        g_keyboard_ready = 1;
        log_text("[usb-hid] keyboard ready\n");
    } else {
        g_mouse_ready = 1;
        log_text("[usb-hid] mouse ready\n");
    }
}

static void hub_probe(usb_dev_t *hub_index, u8 index) {
    (void)hub_index;
    usb_dev_t *hub = &g_devs[index];
    u8 desc[16];
    u16 actual = 0;
    int rc = usb_control(hub, hub->addr, 0xA0, USB_REQ_GET_DESCRIPTOR,
                         (u16)(USB_DESC_HUB << 8), 0, desc, 9, &actual);
    if (rc < 0) {
        log_text("[usb-hid] hub descriptor failed\n");
        return;
    }
    u8 ports = desc[2];
    if (ports == 0 || ports > MAX_HUB_PORTS) {
        ports = MAX_HUB_PORTS;
    }
    hub->num_ports = ports;
    hub->is_hub = 1;
    g_hub_index = index;
    log_u32("[usb-hid] hub ports=", ports);
    for (u8 p = 1; p <= ports; p++) {
        hub->child_addr[p - 1] = 0;
        (void)hub_set_port_feature(hub, p, HUB_FEATURE_PORT_POWER);
    }
    delay_loops(200000);
    for (u8 p = 1; p <= ports; p++) {
        u32 status = 0;
        (void)hub_port_status(hub, p, &status);
        if ((status & USB_PORT_CONNECTION) == 0) {
            continue;
        }
        (void)hub_clear_port_feature(hub, p, HUB_FEATURE_C_PORT_CONNECTION);
        (void)hub_set_port_feature(hub, p, HUB_FEATURE_PORT_RESET);
        delay_loops(100000);
        (void)hub_port_status(hub, p, &status);
        (void)hub_clear_port_feature(hub, p, HUB_FEATURE_C_PORT_RESET);
        if ((status & USB_PORT_ENABLE) == 0) {
            continue;
        }
        u8 speed = USB_SPEED_FULL;
        if (status & USB_PORT_LOW_SPEED) {
            speed = USB_SPEED_LOW;
        } else if (status & USB_PORT_HIGH_SPEED) {
            speed = USB_SPEED_HIGH;
        }
        usb_dev_t *child = 0;
        for (int i = 0; i < MAX_USB_DEVICES; i++) {
            if (!g_devs[i].used) {
                child = &g_devs[i];
                child->used = 1;
                child->parent = (u8)index;
                child->port = p;
                child->speed = speed;
                child->ep0_mps = 8;
                child->addr = 0;
                break;
            }
        }
        if (!child) {
            continue;
        }
        /* enumerate child below */
        log_u32("[usb-hid] hub port ", p);
        u8 new_addr = g_next_addr++;
        child->ep0_mps = 8;
        u8 tmp[8];
        u16 got = 0;
        rc = get_descriptor(child, 0, USB_DESC_DEVICE, 0, tmp, 8);
        if (rc < 0) {
            child->used = 0;
            continue;
        }
        (void)dma_finish(tmp, 8);
        if (tmp[7] >= 8 && tmp[7] <= 64) {
            child->ep0_mps = tmp[7];
        }
        if (set_address(child, new_addr) < 0) {
            child->used = 0;
            continue;
        }
        u8 devdesc[18];
        if (get_descriptor(child, child->addr, USB_DESC_DEVICE, 0, devdesc,
                           sizeof(devdesc)) < 0) {
            child->used = 0;
            continue;
        }
        (void)dma_finish(devdesc, sizeof(devdesc));
        child->vid = (u16)(devdesc[8] | (devdesc[9] << 8));
        child->pid = (u16)(devdesc[10] | (devdesc[11] << 8));
        child->cls = devdesc[4];
        child->sub = devdesc[5];
        child->proto = devdesc[6];
        u8 cfg0[9];
        rc = get_descriptor(child, child->addr, USB_DESC_CONFIGURATION, 0,
                            cfg0, sizeof(cfg0));
        if (rc < 0) {
            child->used = 0;
            continue;
        }
        (void)dma_finish(cfg0, sizeof(cfg0));
        u16 total = (u16)(cfg0[2] | (cfg0[3] << 8));
        if (total < 9 || total > 256) {
            total = 64;
        }
        u8 cfg[256];
        rc = get_descriptor(child, child->addr, USB_DESC_CONFIGURATION, 0,
                            cfg, total);
        if (rc < 0) {
            child->used = 0;
            continue;
        }
        (void)dma_finish(cfg, (u32)rc);
        u16 end = (u16)(rc < (int)total ? rc : (int)total);
        u8 cur_iface = 0xFF;
        u8 hid_iface = 0;
        u8 hid_cls = 0, hid_sub = 0, hid_proto = 0;
        u8 ep_in = 0;
        u16 ep_mps = 0;
        u16 pos = 0;
        while (pos + 2 <= end) {
            u8 dlen = cfg[pos];
            u8 dtype = cfg[pos + 1];
            if (dlen == 0 || pos + dlen > end) {
                break;
            }
            if (dtype == USB_DESC_INTERFACE && dlen >= 9) {
                cur_iface = cfg[pos + 2];
                u8 icls = cfg[pos + 5];
                u8 isub = cfg[pos + 6];
                u8 iproto = cfg[pos + 7];
                if (icls == USB_CLASS_HID) {
                    hid_iface = cur_iface;
                    hid_cls = icls;
                    hid_sub = isub;
                    hid_proto = iproto;
                    ep_in = 0;
                    ep_mps = 0;
                }
            } else if (dtype == USB_DESC_ENDPOINT && dlen >= 7 &&
                       cur_iface == hid_iface && hid_iface != 0xFF) {
                u8 addr = cfg[pos + 2];
                u8 attr = cfg[pos + 3];
                u16 mps = (u16)(cfg[pos + 4] | (cfg[pos + 5] << 8));
                if ((attr & 3U) == 3U && (addr & 0x80U) != 0) {
                    ep_in = addr;
                    ep_mps = mps > 64 ? 64 : mps;
                }
            }
            pos += dlen;
        }
        if (hid_iface != 0xFF && hid_cls == USB_CLASS_HID) {
            child->hid_iface = hid_iface;
            child->hid_cls = hid_cls;
            child->hid_sub = hid_sub;
            child->hid_proto = hid_proto;
            child->ep_in = ep_in;
            child->ep_mps = ep_mps;
        }
        u8 cfgval = cfg0[5] ? cfg0[5] : 1;
        (void)usb_set_configuration(child, cfgval);
        hub->child_addr[p - 1] = child->addr;
        if (hid_cls == USB_CLASS_HID) {
            hid_probe(child);
        }
        (void)got;
        if (rc < 0) {
            (void)rc;
        }
    }
    (void)actual;
}

static int usb_enumerate_root(usb_dev_t *dev) {
    u8 tmp[8];
    dev->ep0_mps = 8;
    dev->addr = 0;
    if (get_descriptor(dev, 0, USB_DESC_DEVICE, 0, tmp, 8) < 0) {
        return -1;
    }
    (void)dma_finish(tmp, 8);
    if (tmp[7] >= 8 && tmp[7] <= 64) {
        dev->ep0_mps = tmp[7];
    }
    u8 new_addr = g_next_addr++;
    if (set_address(dev, new_addr) < 0) {
        return -1;
    }
    u8 devdesc[18];
    if (get_descriptor(dev, new_addr, USB_DESC_DEVICE, 0, devdesc,
                       sizeof(devdesc)) < 0) {
        return -1;
    }
    (void)dma_finish(devdesc, sizeof(devdesc));
    dev->vid = (u16)(devdesc[8] | (devdesc[9] << 8));
    dev->pid = (u16)(devdesc[10] | (devdesc[11] << 8));
    dev->cls = devdesc[4];
    dev->sub = devdesc[5];
    dev->proto = devdesc[6];
    u8 cfg0[9];
    if (get_descriptor(dev, dev->addr, USB_DESC_CONFIGURATION, 0, cfg0,
                       sizeof(cfg0)) < 0) {
        return -1;
    }
    (void)dma_finish(cfg0, sizeof(cfg0));
    u8 cfgval = cfg0[5] ? cfg0[5] : 1;
    (void)usb_set_configuration(dev, cfgval);
    return 0;
}

static int dwc2_init(void) {
    long va = mk_map_device(DWC2_BASE_PA, DWC2_MMIO_SIZE);
    if (va <= 0) {
        return -1;
    }
    g_regs = (volatile u32 *)(unsigned long)va;
    g_dma[0] = 0;
    long pa = mk_phys(g_dma);
    if (pa <= 0) {
        return -1;
    }
    g_dma_pa = (u32)pa;
    g_dma_bus = DWC2_DMA_ALIAS | (g_dma_pa & 0x3FFFFFFFU);
    (void)mk_cache_flush((unsigned long)g_dma, sizeof(g_dma));

    wr(GAHBCFG, 0);
    u32 gusb = rr(GUSBCFG);
    gusb |= GUSBCFG_PHYIF8 | GUSBCFG_FORCEHOSTMODE | (3U << 10);
    gusb &= ~GUSBCFG_ULPI;
    wr(GUSBCFG, gusb);
    wr(GUSBCFG, gusb); /* QEMU mirror write */
    u32 core_hi = 0;
    for (u32 i = 0; i < 100000U; i++) {
        core_hi = rr(GOTGCTL);
        if (core_hi & (1U << 19)) {
            break;
        }
    }
    wr(GRSTCTL, GRSTCTL_CSFTRST);
    for (u32 i = 0; i < 100000U; i++) {
        if ((rr(GRSTCTL) & GRSTCTL_CSFTRST) == 0) {
            break;
        }
    }
    (void)core_hi;
    wr(GRXFSIZ, 1024);
    wr(GNPTXFSIZ, (1024U << 16) | 1024U);
    wr(HPTXFSIZ, (1024U << 16) | 2048U);
    wr(GRSTCTL, GRSTCTL_TXFFLSH | GRSTCTL_RXFFLSH | (0x10U << 6));
    for (u32 i = 0; i < 100000U; i++) {
        if ((rr(GRSTCTL) & (GRSTCTL_TXFFLSH | GRSTCTL_RXFFLSH)) == 0) {
            break;
        }
    }
    wr(GAHBCFG, GAHBCFG_GINT);
    wr(GINTMSK, 0);
    u32 hcfg = rr(HCFG);
    hcfg &= ~3U;
    wr(HCFG, hcfg);
    wr(HFIR, 48000);
    wr(HCINTMSK, 0);
    return 0;
}

static int root_port_reset(usb_dev_t *dev) {
    u32 hprt = rr(HPRT0);
    hprt &= ~(HPRT0_CONNDET | HPRT0_ENACHG | HPRT0_OVRCURRCHG);
    hprt |= HPRT0_PWR;
    wr(HPRT0, hprt);
    delay_loops(100000);
    hprt = rr(HPRT0);
    if ((hprt & HPRT0_CONNSTS) == 0) {
        return -1;
    }
    hprt &= ~(HPRT0_CONNDET | HPRT0_ENACHG | HPRT0_OVRCURRCHG);
    hprt |= HPRT0_PWR | HPRT0_RST;
    wr(HPRT0, hprt);
    delay_loops(100000);
    hprt = rr(HPRT0);
    hprt &= ~HPRT0_RST;
    hprt &= ~(HPRT0_CONNDET | HPRT0_ENACHG | HPRT0_OVRCURRCHG);
    wr(HPRT0, hprt);
    delay_loops(100000);
    hprt = rr(HPRT0);
    if ((hprt & HPRT0_ENA) == 0) {
        return -1;
    }
    u32 spd = (hprt & HPRT0_SPD_MASK) >> HPRT0_SPD_SHIFT;
    if (spd == 0) {
        dev->speed = USB_SPEED_HIGH;
    } else if (spd == 1) {
        dev->speed = USB_SPEED_FULL;
    } else {
        dev->speed = USB_SPEED_LOW;
    }
    return 0;
}

int usb_hid_init(void) {
    if (g_inited) {
        return 0;
    }
    for (int i = 0; i < MAX_USB_DEVICES; i++) {
        memset(&g_devs[i], 0, sizeof(g_devs[i]));
    }
    g_next_addr = 1;
    g_hub_index = 0xFF;
    g_keyboard_ready = 0;
    g_mouse_ready = 0;
    g_ev_head = 0;
    g_ev_tail = 0;
    log_text("[usb-hid] dwc2 host init\n");
    if (dwc2_init() != 0) {
        log_text("[usb-hid] dwc2 map/reset failed\n");
        return -1;
    }
    usb_dev_t *root = &g_devs[0];
    root->used = 1;
    root->ep0_mps = 8;
    if (root_port_reset(root) != 0) {
        log_text("[usb-hid] no root port device\n");
        g_inited = 1;
        return 0;
    }
    log_text("[usb-hid] root port connected\n");
    if (usb_enumerate_root(root) != 0) {
        log_text("[usb-hid] root enumerate failed\n");
        g_inited = 1;
        return 0;
    }
    if (root->cls == USB_CLASS_HUB) {
        hub_probe(root, 0);
    } else if (root->cls == USB_CLASS_HID) {
        root->hid_iface = 0;
        root->hid_cls = root->cls;
        root->hid_sub = root->sub;
        root->hid_proto = root->proto;
        hid_probe(root);
    }
    g_inited = 1;
    if (!g_keyboard_ready && !g_mouse_ready) {
        log_text("[usb-hid] no HID device ready\n");
    }
    (void)g_hub_index;
    (void)g_hid_ready;
    return 0;
}

int usb_hid_poll(void) {
    int count = 0;
    if (!g_inited || !g_regs) {
        return 0;
    }
    for (int i = 0; i < MAX_USB_DEVICES; i++) {
        usb_dev_t *dev = &g_devs[i];
        if (!dev->used || dev->hid_kind == 0 || dev->ep_in == 0) {
            continue;
        }
        u16 mps = dev->ep_mps ? dev->ep_mps : 8;
        if (mps > HID_REPORT_MAX) {
            mps = HID_REPORT_MAX;
        }
        u32 actual = 0;
        int rc = dwc2_xfer(dev->addr, dev->ep_in & 0x0F, 1,
                           USB_EP_INTERRUPT,
                           dev->speed == USB_SPEED_LOW, mps, TSIZ_PID_DATA0,
                           0, dev->report, mps, &actual);
        if (rc > 0 && actual > 0) {
            if (dev->hid_kind == 1) {
                keyboard_report(dev, dev->report, actual);
            } else {
                mouse_report(dev, dev->report, actual);
            }
            count++;
        }
    }
    return count;
}

int usb_hid_read_event(oa_input_event_t *out) {
    if (!out) {
        return -22;
    }
    if (g_ev_tail == g_ev_head) {
        return 0;
    }
    *out = g_events[g_ev_tail];
    g_ev_tail = (g_ev_tail + 1) % HID_KEY_QUEUE;
    return 1;
}

int usb_hid_keyboard_ready(void) {
    return g_keyboard_ready;
}

int usb_hid_mouse_ready(void) {
    return g_mouse_ready;
}
