/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * Raspberry Pi 5 / BCM2712 display driver (firmware mailbox framebuffer).
 *
 * This is an EL0 user-space driver linked into system/display through the
 * display.v1 direct user implementation.  The kernel only provides generic
 * mechanisms:
 *   - the app MMIO window maps mailbox page 0x107c013000 at 0x48600000;
 *   - rt_phys() converts the low mailbox property buffer to its bus address;
 *   - rt_map_phys() maps the firmware-allocated framebuffer into the process;
 *   - rt_cache_flush() cleans/invalidates CPU cache lines for DMA coherence.
 * There are no display-specific syscalls.
 *
 * BCM2712 has two HDMI outputs in the SoC (HDMI0/HDMI1) with PixelValve/MOP
 * display pipelines, but this bring-up driver lets the VideoCore firmware
 * own HDMI timing, EDID and pixel clocks.  It talks to the BCM2835-compatible
 * property mailbox at CPU 0x107c013880 to query the native mode, allocate a
 * framebuffer and pan it to offset 0.  The returned framebuffer lives in the
 * low 32-bit RAM window; boot-rpi5 maps that identity Normal cacheable and
 * rt_map_phys() reserves its pages in the PMM so later allocations cannot
 * overwrite the scanout buffer.
 *
 * The mailbox property sequence, BCM54213-independent HDMI quirks (Pi5
 * firmware can report a 16bpp pitch even when 32bpp was requested), and
 * mode/format handling follow YiYiYa's duck/modules/gpu/bcm2712.c.
 */

#include "display_ops.h"
#include "runtime.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned long long u64;

#define BCM2712_HDMI_COUNT 2
/* The app MMIO window maps physical mailbox page 0x107c013000 here. */
#define BCM2712_MAILBOX_MMIO_BASE 0x48600000UL
#define BCM2712_MAILBOX_REG_OFFSET 0x880U
#define BCM2712_MAILBOX_BASE \
    (BCM2712_MAILBOX_MMIO_BASE + BCM2712_MAILBOX_REG_OFFSET)

#define MBOX_READ 0x00U
#define MBOX_STATUS 0x18U
#define MBOX_WRITE 0x20U
#define MBOX_STATUS_WF (1U << 31)
#define MBOX_STATUS_RE (1U << 30)
#define MBOX_PROP_CHANNEL 8U

#define VC_SUCCESS 0x80000000U

#define VC_TAG_GET_FIRMWARE_REV 0x00000001U
#define VC_TAG_ALLOCATE_BUFFER 0x00040001U
#define VC_TAG_GET_PHYS_WH 0x00040003U
#define VC_TAG_SET_PHYS_WH 0x00048003U
#define VC_TAG_GET_VIRT_WH 0x00040004U
#define VC_TAG_SET_VIRT_WH 0x00048004U
#define VC_TAG_GET_DEPTH 0x00040005U
#define VC_TAG_SET_DEPTH 0x00048005U
#define VC_TAG_GET_PIXEL_ORDER 0x00040006U
#define VC_TAG_SET_PIXEL_ORDER 0x00048006U
#define VC_TAG_GET_PITCH 0x00040008U
#define VC_TAG_SET_VIRT_OFFSET 0x00048009U

#define MBOX_WORDS 40U
#define DISPLAY_HANDLES 4

typedef struct {
    int ready;
    u32 width;
    u32 height;
    u32 bpp;
    u32 pitch;
    u32 format;
    u32 fb_phys;
    u32 fb_size;
    unsigned long map_va;
    unsigned long map_size;
    unsigned long fb_va;
} display_state_t;

/* The mailbox property buffer must live below 4 GiB and be 16-byte aligned.
 * 256-byte alignment keeps the 160-byte buffer inside one 4 KiB data page so
 * its physical pages are contiguous; the data page is mapped from low PMM
 * memory, so rt_phys() yields a usable 32-bit bus address. */
static volatile u32 g_mbox[MBOX_WORDS] __attribute__((aligned(256)));
static display_state_t g_displays[BCM2712_HDMI_COUNT];
static int g_mailbox_ready;
static u32 g_fw_rev;

static inline u32 mbox_read(u32 off) {
    return *(volatile u32 *)(unsigned long)(BCM2712_MAILBOX_BASE + off);
}

static inline void mbox_write(u32 off, u32 val) {
    *(volatile u32 *)(unsigned long)(BCM2712_MAILBOX_BASE + off) = val;
}

static int mailbox_post(u32 addr, u32 *reply_addr) {
    /* Drain any stale messages on the property channel. */
    u32 t;
    for (t = 0; t < 1000000U; t++) {
        u32 status = mbox_read(MBOX_STATUS);
        if (status & MBOX_STATUS_RE) {
            break;
        }
        (void)mbox_read(MBOX_READ);
    }
    if (t >= 1000000U) {
        return -1;
    }
    for (t = 0; t < 1000000U; t++) {
        if ((mbox_read(MBOX_STATUS) & MBOX_STATUS_WF) == 0) {
            break;
        }
    }
    if (t >= 1000000U) {
        return -1;
    }
    mbox_write(MBOX_WRITE, (addr & ~0x0fU) | MBOX_PROP_CHANNEL);
    for (t = 0; t < 1000000U; t++) {
        u32 status = mbox_read(MBOX_STATUS);
        if ((status & MBOX_STATUS_RE) == 0) {
            u32 msg = mbox_read(MBOX_READ);
            if ((msg & 0x0fU) == MBOX_PROP_CHANNEL) {
                *reply_addr = msg & ~0x0fU;
                return 0;
            }
        }
    }
    return -1;
}

/* Send the property buffer currently described by g_mbox[0] and return the
 * firmware response code (VC_SUCCESS on success, 0 on timeout). */
static u32 mailbox_call(void) {
    u32 len = g_mbox[0];
    if (len < 16U || len > MBOX_WORDS * 4U) {
        return 0;
    }
    unsigned long va = (unsigned long)&g_mbox[0];
    long phys = rt_phys((const void *)va);
    if (phys <= 0 || (unsigned long)phys > 0xffffffffUL ||
        ((unsigned long)phys & 0x0fUL) != 0) {
        return 0;
    }
    if (rt_cache_flush(va, len) != 0) {
        return 0;
    }
    u32 reply = 0;
    if (mailbox_post((u32)phys, &reply) != 0) {
        return 0;
    }
    if (rt_cache_flush(va, len) != 0) {
        return 0;
    }
    return g_mbox[1];
}

static int mailbox_probe(void) {
    u32 i = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_GET_FIRMWARE_REV;
    g_mbox[i++] = 4;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[0] = i * 4U;
    if (mailbox_call() != VC_SUCCESS) {
        return -1;
    }
    g_fw_rev = g_mbox[5];
    return 0;
}

/* Ask firmware for the physical width/height/depth currently driven from
 * HDMI EDID.  Returns 0 only when usable values were written. */
static int display_query_native(u32 *width, u32 *height, u32 *bpp) {
    u32 i = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_GET_PHYS_WH;
    g_mbox[i++] = 8;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_GET_DEPTH;
    g_mbox[i++] = 4;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[0] = i * 4U;
    if (mailbox_call() != VC_SUCCESS) {
        return -1;
    }
    u32 w = g_mbox[5];
    u32 h = g_mbox[6];
    u32 depth = g_mbox[10];
    if (w < 16U || h < 16U) {
        return -1;
    }
    *width = w;
    *height = h;
    if (depth == 16U || depth == 24U || depth == 32U) {
        *bpp = depth;
    }
    return 0;
}

static int display_alloc(int instance, u32 width, u32 height, u32 req_bpp) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT || width == 0 ||
        height == 0 || (req_bpp != 16U && req_bpp != 24U &&
                        req_bpp != 32U)) {
        return -22;
    }

    u32 i = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_SET_PHYS_WH;
    g_mbox[i++] = 8;
    g_mbox[i++] = 8;
    g_mbox[i++] = width;
    g_mbox[i++] = height;
    g_mbox[i++] = VC_TAG_SET_VIRT_WH;
    g_mbox[i++] = 8;
    g_mbox[i++] = 8;
    g_mbox[i++] = width;
    g_mbox[i++] = height;
    g_mbox[i++] = VC_TAG_SET_DEPTH;
    g_mbox[i++] = 4;
    g_mbox[i++] = 4;
    g_mbox[i++] = req_bpp;
    g_mbox[i++] = VC_TAG_SET_PIXEL_ORDER;
    g_mbox[i++] = 4;
    g_mbox[i++] = 4;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_ALLOCATE_BUFFER;
    g_mbox[i++] = 8;
    g_mbox[i++] = 8;
    g_mbox[i++] = 16;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[0] = i * 4U;
    if (mailbox_call() != VC_SUCCESS) {
        return -1;
    }
    u32 raw_phys = g_mbox[23];
    u32 fb_size = g_mbox[24];
    if (raw_phys == 0 || fb_size == 0) {
        return -1;
    }

    u32 pitch = width * (req_bpp / 8U);
    i = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_GET_PITCH;
    g_mbox[i++] = 4;
    g_mbox[i++] = 4;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[0] = i * 4U;
    if (mailbox_call() == VC_SUCCESS && g_mbox[5] != 0) {
        pitch = g_mbox[5];
    }

    /* Pi5 firmware can round the allocation to 16bpp even when 32bpp was
     * requested; the pitch is the authoritative format indicator. */
    u32 real_bpp = req_bpp;
    if (width != 0 && pitch >= width) {
        u32 candidate = (pitch / width) * 8U;
        if (candidate == 16U || candidate == 24U || candidate == 32U) {
            real_bpp = candidate;
        }
    }
    u32 format = OA_DISPLAY_FMT_ARGB8888;
    if (real_bpp == 16U) {
        format = OA_DISPLAY_FMT_RGB565;
    } else if (real_bpp == 24U) {
        format = OA_DISPLAY_FMT_RGB888;
    }

    u32 fb_phys = raw_phys & ~0x3fU;
    unsigned long map_pa = (unsigned long)fb_phys & ~0xFFFUL;
    unsigned long map_off = (unsigned long)fb_phys & 0xFFFUL;
    unsigned long map_size =
        ((unsigned long)fb_size + map_off + 0xFFFUL) & ~0xFFFUL;
    if (map_pa == 0 || map_size == 0) {
        return -1;
    }
    long mapped = rt_map_phys(map_pa, map_size);
    if (mapped <= 0) {
        return -12;
    }

    /* Show offset 0 of this framebuffer on the selected HDMI output. */
    i = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = VC_TAG_SET_VIRT_OFFSET;
    g_mbox[i++] = 8;
    g_mbox[i++] = 8;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[i++] = 0;
    g_mbox[0] = i * 4U;
    (void)mailbox_call();

    unsigned long old_map_va = g_displays[instance].map_va;
    unsigned long old_map_size = g_displays[instance].map_size;
    display_state_t next = {0};
    next.ready = 1;
    next.width = width;
    next.height = height;
    next.bpp = real_bpp;
    next.pitch = pitch;
    next.format = format;
    next.fb_phys = fb_phys;
    next.fb_size = fb_size;
    next.map_va = (unsigned long)mapped;
    next.map_size = map_size;
    next.fb_va = (unsigned long)mapped + map_off;
    g_displays[instance] = next;
    if (old_map_va != 0 && old_map_va != next.map_va) {
        (void)rt_unmap_phys(old_map_va, old_map_size);
    }
    return 0;
}

static int display_init_instance(int instance) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT) {
        return -22;
    }
    if (g_displays[instance].ready) {
        return 0;
    }
    if (!g_mailbox_ready) {
        if (mailbox_probe() != 0) {
            return -1;
        }
        g_mailbox_ready = 1;
    }
    u32 width = 1024;
    u32 height = 768;
    u32 bpp = 32;
    u32 nw = 0;
    u32 nh = 0;
    u32 nb = 32;
    if (display_query_native(&nw, &nh, &nb) == 0) {
        width = nw;
        height = nh;
        bpp = nb;
    }
    return display_alloc(instance, width, height, bpp);
}

static int display_info_instance(int instance, display_info_t *out) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready || !out) {
        return -22;
    }
    const display_state_t *st = &g_displays[instance];
    out->width = st->width;
    out->height = st->height;
    out->bpp = st->bpp;
    out->pitch = st->pitch;
    out->format = st->format;
    out->fb_phys = st->fb_phys;
    out->fb_size = st->fb_size;
    return 0;
}

static int display_set_mode_instance(int instance, u32 width, u32 height,
                                     u32 bpp) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready) {
        return -22;
    }
    return display_alloc(instance, width, height, bpp);
}

static u16 display_color16(u32 rgb888, u32 format) {
    u32 r = (rgb888 >> 16) & 0xffU;
    u32 g = (rgb888 >> 8) & 0xffU;
    u32 b = rgb888 & 0xffU;
    if (format == OA_DISPLAY_FMT_RGB555) {
        return (u16)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    }
    if (format == OA_DISPLAY_FMT_BGR565) {
        return (u16)(((b << 8) & 0xf800U) | ((g << 3) & 0x07e0U) |
                     (r >> 3));
    }
    /* RGB565, little-endian halfword. */
    return (u16)(((r << 8) & 0xf800U) | ((g << 3) & 0x07e0U) | (b >> 3));
}

static int display_fill_rect_instance(int instance, u32 x, u32 y,
                                      u32 width, u32 height, u32 rgb888) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready || width == 0 || height == 0) {
        return -22;
    }
    const display_state_t *st = &g_displays[instance];
    if (x >= st->width || y >= st->height) {
        return 0;
    }
    if (width > st->width - x) {
        width = st->width - x;
    }
    if (height > st->height - y) {
        height = st->height - y;
    }
    u8 *base = (u8 *)st->fb_va;
    if (!base) {
        return -22;
    }
    if (st->bpp == 16U) {
        u16 pixel = display_color16(rgb888, st->format);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u16 *row = (u16 *)(base + (u64)(y + row_index) * st->pitch);
            for (u32 col = 0; col < width; col++) {
                row[x + col] = pixel;
            }
        }
    } else if (st->bpp == 24U) {
        u8 r = (u8)((rgb888 >> 16) & 0xffU);
        u8 g = (u8)((rgb888 >> 8) & 0xffU);
        u8 b = (u8)(rgb888 & 0xffU);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u8 *row = base + (u64)(y + row_index) * st->pitch;
            for (u32 col = 0; col < width; col++) {
                u32 px = x + col;
                row[px * 3U] = b;
                row[px * 3U + 1U] = g;
                row[px * 3U + 2U] = r;
            }
        }
    } else {
        u32 pixel = 0xff000000U | (rgb888 & 0x00ffffffU);
        for (u32 row_index = 0; row_index < height; row_index++) {
            u32 *row = (u32 *)(base + (u64)(y + row_index) * st->pitch);
            for (u32 col = 0; col < width; col++) {
                row[x + col] = pixel;
            }
        }
    }
    return 0;
}

static int display_fill_instance(int instance, u32 rgb888) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready) {
        return -22;
    }
    return display_fill_rect_instance(instance, 0, 0,
                                      g_displays[instance].width,
                                      g_displays[instance].height, rgb888);
}

static int display_flush_instance(int instance) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready) {
        return -22;
    }
    const display_state_t *st = &g_displays[instance];
    if (!st->fb_va) {
        return -22;
    }
    u64 bytes = (u64)st->pitch * st->height;
    if (st->fb_size != 0 && bytes > st->fb_size) {
        bytes = st->fb_size;
    }
    if (bytes == 0) {
        bytes = st->fb_size;
    }
    if (bytes != 0) {
        long rc = rt_cache_flush(st->fb_va, (unsigned long)bytes);
        if (rc < 0) {
            return (int)rc;
        }
    }
    return 0;
}

static int display_flush_rect_instance(int instance, u32 x, u32 y,
                                       u32 width, u32 height) {
    if (instance < 0 || instance >= BCM2712_HDMI_COUNT ||
        !g_displays[instance].ready || width == 0 || height == 0) {
        return -22;
    }
    const display_state_t *st = &g_displays[instance];
    if (!st->fb_va) {
        return -22;
    }
    if (x >= st->width || y >= st->height) {
        return 0;
    }
    if (width > st->width - x) {
        width = st->width - x;
    }
    if (height > st->height - y) {
        height = st->height - y;
    }
    u64 bytes_pp = st->bpp == 16U ? 2U : (st->bpp == 24U ? 3U : 4U);
    u64 start_off = (u64)y * st->pitch + (u64)x * bytes_pp;
    u64 end_off = (u64)(y + height - 1U) * st->pitch +
                  (u64)(x + width) * bytes_pp;
    if (st->fb_size != 0 && end_off > st->fb_size) {
        end_off = st->fb_size;
    }
    if (end_off <= start_off) {
        return 0;
    }
    long rc = rt_cache_flush(st->fb_va + (unsigned long)start_off,
                             (unsigned long)(end_off - start_off));
    return rc < 0 ? (int)rc : 0;
}

const oa_display_ops_t display_bcm2712_ops = {
    .init = display_init_instance,
    .info = display_info_instance,
    .set_mode = display_set_mode_instance,
    .fill = display_fill_instance,
    .fill_rect = display_fill_rect_instance,
    .flush = display_flush_instance,
    .flush_rect = display_flush_rect_instance,
};

#ifndef OA_DISPLAY_OPS_ONLY
static int g_handles[DISPLAY_HANDLES] = {-1, -1, -1, -1};

static int text_same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int display_parse_name(const char *name) {
    if (!name || !name[0]) {
        return 0;
    }
    if (text_same(name, "hdmi0") || text_same(name, "fb0") ||
        text_same(name, "display") || text_same(name, "0")) {
        return 0;
    }
    if (text_same(name, "hdmi1") || text_same(name, "fb1") ||
        text_same(name, "1")) {
        return 1;
    }
    return -1;
}

static int handle_instance(int dev) {
    if (dev < 0 || dev >= DISPLAY_HANDLES || g_handles[dev] < 0) {
        return -1;
    }
    return g_handles[dev];
}

int display_open(const char *name) {
    int instance = display_parse_name(name);
    if (instance < 0) {
        return -2;
    }
    if (display_bcm2712_ops.init(instance) != 0) {
        return -2;
    }
    for (int i = 0; i < DISPLAY_HANDLES; i++) {
        if (g_handles[i] < 0) {
            g_handles[i] = instance;
            return i;
        }
    }
    return -12;
}

int display_close(int dev) {
    if (handle_instance(dev) < 0) {
        return -22;
    }
    g_handles[dev] = -1;
    return 0;
}

int display_info(int dev, display_info_t *out) {
    int instance = handle_instance(dev);
    return instance >= 0 ? display_bcm2712_ops.info(instance, out) : -22;
}

void *display_map(int dev, unsigned long *size) {
    int instance = handle_instance(dev);
    if (instance < 0 || !g_displays[instance].ready) {
        return 0;
    }
    if (size) {
        *size = g_displays[instance].fb_size;
    }
    return (void *)g_displays[instance].fb_va;
}

int display_unmap(int dev) {
    return handle_instance(dev) >= 0 ? 0 : -22;
}

int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    int instance = handle_instance(dev);
    return instance >= 0
               ? display_bcm2712_ops.set_mode(instance, width, height, bpp)
               : -22;
}

int display_fill(int dev, unsigned int rgb888) {
    int instance = handle_instance(dev);
    return instance >= 0 ? display_bcm2712_ops.fill(instance, rgb888) : -22;
}

int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    int instance = handle_instance(dev);
    return instance >= 0
               ? display_bcm2712_ops.fill_rect(instance, x, y, width, height,
                                               rgb888)
               : -22;
}

int display_flush(int dev) {
    int instance = handle_instance(dev);
    return instance >= 0 ? display_bcm2712_ops.flush(instance) : -22;
}

int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    int instance = handle_instance(dev);
    return instance >= 0
               ? display_bcm2712_ops.flush_rect(instance, x, y, width, height)
               : -22;
}
#endif /* OA_DISPLAY_OPS_ONLY */
