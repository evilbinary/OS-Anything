/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * AudioReach graph configuration, APPS SMMU PCM buffer mapping and the
 * persistent 48 kHz stereo S16_LE playback ring.
 */

#include "snd_internal.h"

#include <string.h>

/* ---- AudioReach graph packet formatting -------------------------------- */

static const struct {
    uint32_t type;
    uint32_t id;
    uint32_t inputs;
    uint32_t outputs;
} g_graph_modules[] = {
    {0x07001000u, 0x6001u, 0, 1},
    {0x07001005u, 0x6002u, 1, 1},
    {0x07001003u, 0x6003u, 1, 1},
    {0x07001002u, 0x6004u, 1, 1},
    {0x07001015u, 0x6101u, 1, 1},
    {0x07001023u, 0x6102u, 1, 0},
};

static void graph_param(uint8_t *p, uint32_t instance, uint32_t param,
                        uint32_t size) {
    snd_put32(p, instance);
    snd_put32(p + 4, param);
    snd_put32(p + 8, size);
}

static void graph_prop(uint8_t *p, uint32_t prop, uint32_t value) {
    snd_put32(p, prop);
    snd_put32(p + 4, 4);
    snd_put32(p + 8, value);
}

static uint32_t graph_build_open(uint8_t *p) {
    uint32_t off = 40;
    /* Subgraph list. */
    graph_param(p + off, 1, 0x08001001, 96);
    snd_put32(p + off + 16, 2);
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *sg = p + off + 20 + 44 * i;
        snd_put32(sg, i ? 0x4010u : 0x4001u);
        snd_put32(sg + 4, 3);
        graph_prop(sg + 8, 0x0800100eu, 2);
        graph_prop(sg + 20, 0x0800100fu, i ? 1u : 2u);
        graph_prop(sg + 32, 0x08001010u, 1);
    }
    off += 112;
    /* Container list. */
    graph_param(p + off, 1, 0x08001000, 128);
    snd_put32(p + off + 16, 2);
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *c = p + off + 20 + 60 * i;
        snd_put32(c, i ? 0x5010u : 0x5001u);
        snd_put32(c + 4, 4);
        snd_put32(c + 8, 0x08001011u);
        snd_put32(c + 12, 8);
        snd_put32(c + 16, 1);
        snd_put32(c + 20, i ? 3u : 2u);
        graph_prop(c + 24, 0x08001012u, 1);
        graph_prop(c + 36, 0x08001013u, 8192);
        graph_prop(c + 48, 0x08001014u, 2);
    }
    off += 144;
    /* Module list per container. */
    graph_param(p + off, 1, 0x08001002, 96);
    snd_put32(p + off + 16, 2);
    uint8_t *ml = p + off + 20;
    for (unsigned group = 0; group < 2; group++) {
        unsigned first = group ? 4 : 0;
        unsigned count = group ? 2 : 4;
        snd_put32(ml, group ? 0x4010u : 0x4001u);
        snd_put32(ml + 4, group ? 0x5010u : 0x5001u);
        snd_put32(ml + 8, count);
        for (unsigned i = 0; i < count; i++) {
            snd_put32(ml + 12 + 8 * i, g_graph_modules[first + i].type);
            snd_put32(ml + 16 + 8 * i, g_graph_modules[first + i].id);
        }
        ml += 12 + 8 * count;
    }
    off += 112;
    /* Module definitions. */
    graph_param(p + off, 1, 0x08001003, 152);
    snd_put32(p + off + 16, 6);
    for (unsigned i = 0; i < 6; i++) {
        uint8_t *m = p + off + 20 + 24 * i;
        snd_put32(m, g_graph_modules[i].id);
        snd_put32(m + 4, 1);
        snd_put32(m + 8, 0x08001015u);
        snd_put32(m + 12, 8);
        snd_put32(m + 16, g_graph_modules[i].inputs);
        snd_put32(m + 20, g_graph_modules[i].outputs);
    }
    off += 168;
    /* Connections. */
    graph_param(p + off, 1, 0x08001004, 88);
    snd_put32(p + off + 16, 5);
    for (unsigned i = 0; i < 5; i++) {
        uint8_t *c = p + off + 20 + 16 * i;
        snd_put32(c, g_graph_modules[i].id);
        snd_put32(c + 4, 1);
        snd_put32(c + 8, g_graph_modules[i + 1].id);
        snd_put32(c + 12, 2);
    }
    return off + 104;
}

uint32_t snd_graph_packet(uint8_t *p, uint32_t capacity, unsigned step,
                          uint32_t token) {
    if (!p || capacity < SND_GRAPH_PACKET_BYTES || step > 7) {
        return 0;
    }
    memset(p, 0, SND_GRAPH_PACKET_BYTES);
    uint32_t bytes = 0;
    uint32_t opcode = 0x01001006u;
    if (step == 0) {
        opcode = 0x01001000u;
        bytes = graph_build_open(p);
    } else if (step == 1 || step == 2) {
        bytes = 88;
        graph_param(p + 40, step == 1 ? 0x6002u : 0x6003u, 0x08001008u, 32);
        snd_put32(p + 56, 1);
        snd_put32(p + 60, 0x09001000u);
        snd_put32(p + 64, 20);
        snd_put16(p + 68, 16);
        snd_put16(p + 70, 1);
        snd_put16(p + 72, 16);
        snd_put16(p + 74, 15);
        snd_put16(p + 76, 1);
        snd_put16(p + 78, step == 1 ? 1 : 3);
        snd_put16(p + 82, 2);
        p[84] = 1;
        p[85] = 2;
    } else if (step == 3) {
        bytes = 64;
        graph_param(p + 40, 0x6004u, 0x08001006u, 8);
    } else if (step == 4) {
        bytes = 68;
        graph_param(p + 40, 0x6101u, 0x08001024u, 12);
        snd_put32(p + 56, 48000);
        snd_put16(p + 60, 16);
        snd_put16(p + 62, 2);
        snd_put16(p + 64, 1);
        snd_put16(p + 66, 2);
    } else if (step == 5) {
        bytes = 152;
        graph_param(p + 40, 0x6102u, 0x08001017u, 16);
        snd_put32(p + 56, 48000);
        snd_put16(p + 60, 16);
        snd_put16(p + 62, 2);
        snd_put32(p + 64, 1);
        graph_param(p + 72, 0x6102u, 0x08001018u, 8);
        snd_put32(p + 88, 1);
        graph_param(p + 96, 0x6102u, 0x08001063u, 16);
        snd_put32(p + 112, 2);
        snd_put32(p + 116, 1);
        snd_put32(p + 120, 3);
        graph_param(p + 128, 0x6102u, 0x08001176u, 8);
    } else if (step == 6) {
        bytes = 88;
        graph_param(p + 40, 0x6001u, 0x0800100cu, 32);
        snd_put32(p + 56, 1);
        snd_put32(p + 60, 0x09001000u);
        snd_put32(p + 64, 36);
        snd_put32(p + 68, 48000);
        snd_put16(p + 72, 16);
        snd_put16(p + 74, 1);
        snd_put16(p + 76, 16);
        snd_put16(p + 78, 15);
        snd_put16(p + 80, 1);
        snd_put16(p + 82, 2);
        p[84] = 1;
        p[85] = 2;
    } else {
        opcode = 0x01001004u;
        bytes = 72;
        graph_param(p + 40, 1, 0x08001005u, 16);
        snd_put32(p + 56, 2);
        snd_put32(p + 60, 0x4001u);
        snd_put32(p + 64, 0x4010u);
    }
    snd_put32(p, (bytes << 8) | 0x60);
    snd_put32(p + 4, 0x302);
    snd_put32(p + 8, step == 6 ? 0x10000000u : 1u);
    snd_put32(p + 12, step == 6 ? 0x6001u : 1u);
    snd_put32(p + 16, token);
    snd_put32(p + 20, opcode);
    snd_put32(p + 36, bytes - 40);
    return bytes;
}

static struct {
    unsigned initialized;
    unsigned step;
    unsigned waiting;
    unsigned failed;
    unsigned done;
    unsigned open_sent;
    unsigned last_opcode;
    unsigned tx_pending;
    uint32_t tx_bytes;
    int response;
    uint32_t token;
    uint32_t status;
    uint64_t deadline;
    uint8_t packet[SND_GRAPH_PACKET_BYTES];
} g_graph;

unsigned snd_graph_is_open(void) { return g_graph.open_sent; }
void snd_graph_mark_closed(void) { g_graph.open_sent = 0; }

int snd_graph_begin(void) {
    if (g_graph.initialized) {
        return -1;
    }
    memset(&g_graph, 0, sizeof(g_graph));
    g_graph.initialized = 1;
    g_graph.token = 0x200;
    return 0;
}

void snd_graph_receive(const uint8_t *p, uint32_t bytes) {
    if (!g_graph.waiting || g_graph.response || g_graph.done || !p ||
        bytes < 32) {
        return;
    }
    uint32_t h = snd_le32(p);
    uint32_t hdr = ((h >> 4) & 15u) * 4u;
    if ((h & 15u) || hdr < 24 || hdr > bytes || bytes - hdr < 8 ||
        (h >> 8) != bytes) {
        return;
    }
    uint32_t request_dest = g_graph.step == 6 ? 0x6001u : 1u;
    uint32_t request_src = g_graph.step == 6 ? 0x10000000u : 1u;
    static const uint32_t module_sources[] = {1, 0x6002, 0x6003, 0x6004,
                                              0x6101, 0x6102, 0x6001, 1};
    uint32_t source = snd_le32(p + 8);
    if ((snd_le32(p + 4) & SND_GPR_DOMAIN_MASK) != 0x203 ||
        snd_le32(p + 12) != request_src ||
        (source != request_dest && source != 1 &&
         source != module_sources[g_graph.step]) ||
        snd_le32(p + 16) != g_graph.token ||
        snd_le32(p + 20) != SND_BASIC_RSP ||
        snd_le32(p + hdr) != g_graph.last_opcode) {
        return;
    }
    g_graph.status = snd_le32(p + hdr + 4);
    g_graph.response = g_graph.status ? -1 : 1;
}

static int graph_send_close(void) {
    g_graph.step = 7;
    g_graph.token++;
    g_graph.waiting = 0;
    g_graph.response = 0;
    g_graph.tx_pending = 0;
    g_graph.deadline = snd_now_ms() + 5000u;
    return 1;
}

static int graph_fail(void) {
    if (!g_graph.failed) {
        snd_log("[snd] graph failure step=%u status=%x\n", g_graph.step,
                g_graph.status);
    }
    g_graph.failed = 1;
    g_graph.waiting = 0;
    if (g_graph.step == 7 || !g_graph.open_sent) {
        g_graph.done = 1;
        return -1;
    }
    return graph_send_close();
}

int snd_graph_poll(void) {
    if (!g_graph.initialized) {
        return -1;
    }
    if (g_graph.done) {
        return g_graph.failed ? -1 : 0;
    }
    uint64_t now = snd_now_ms();
    if (g_graph.waiting) {
        if (!g_graph.response) {
            if (now < g_graph.deadline) {
                return 1;
            }
            snd_log("[snd] graph timeout step=%u token=%u\n", g_graph.step,
                    g_graph.token);
            return graph_fail();
        }
        if (g_graph.response < 0) {
            return graph_fail();
        }
        snd_log("[snd] graph step=%u ok\n", g_graph.step);
        g_graph.waiting = 0;
        g_graph.token++;
        if (g_graph.step == 6) {
            g_graph.done = 1;
            return 0;
        }
        if (g_graph.step == 7) {
            g_graph.open_sent = 0;
            g_graph.done = 1;
            return g_graph.failed ? -1 : 0;
        }
        g_graph.step++;
    }
    if (!g_graph.tx_pending) {
        uint32_t bytes = snd_graph_packet(g_graph.packet,
                                          sizeof(g_graph.packet), g_graph.step,
                                          g_graph.token);
        if (!bytes) {
            return graph_fail();
        }
        g_graph.last_opcode = snd_le32(g_graph.packet + 20);
        g_graph.tx_bytes = bytes;
        g_graph.tx_pending = 1;
        g_graph.deadline = now + 5000u;
    }
    int rc = snd_transport_send(0, g_graph.packet, g_graph.tx_bytes);
    if (rc < 0) {
        return graph_fail();
    }
    if (rc > 0) {
        if (now < g_graph.deadline) {
            return 1;
        }
        return graph_fail();
    }
    if (!g_graph.step) {
        g_graph.open_sent = 1;
    }
    g_graph.tx_pending = 0;
    g_graph.waiting = 1;
    g_graph.response = 0;
    g_graph.deadline = now + 5000u;
    return 1;
}

/* ---- APPS SMMU PCM buffer ---------------------------------------------- */

#define APPS_SMMU_PA 0x15000000ULL
#define APPS_SMMU_SIZE 0x100000u
#define SND_DMA_PAGES 4u /* root, middle, leaf, 64 KiB frame */
#define SND_SMR_VALID (1u << 31)

static struct {
    unsigned mapped;
    unsigned ready;
    unsigned attempted;
    unsigned published;
    unsigned bank_touched;
    unsigned saved_count;
    uint32_t cb;
    uint32_t smr;
    uint32_t cb_base;
    uint32_t gr1;
    uint32_t bits;
    uint32_t old_smr;
    uint32_t old_s2cr;
    uintptr_t va;
    struct {
        uint64_t ref;
        uint64_t pa;
        uint64_t va;
        uint32_t size;
    } pages[SND_DMA_PAGES];
    struct {
        uint32_t off;
        uint32_t wide;
        uint64_t old;
    } saved[16];
    /* GPR map request state. */
    unsigned map_step; /* 0 = map, 1 = unmap */
    unsigned map_waiting;
    int map_response;
    uint32_t map_token;
    uint32_t map_handle;
    uint32_t map_status;
    uint64_t map_deadline;
} g_dma;

static inline uint32_t smmu_rd(uint32_t off) {
    return *(volatile uint32_t *)(g_dma.va + off);
}

static inline void smmu_wr(uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(g_dma.va + off) = value;
    snd_barrier();
}

static void smmu_wr64(uint32_t off, uint64_t value) {
    *(volatile uint64_t *)(g_dma.va + off) = value;
    snd_barrier();
}

static uint64_t smmu_rd64(uint32_t off) {
    return *(volatile uint64_t *)(g_dma.va + off);
}

static int smmu_sync(void) {
    smmu_wr(g_dma.cb_base + 0x610, g_dma.cb + 1);
    smmu_wr(g_dma.cb_base + 0x7f0, 0xffffffffu);
    snd_barrier();
    uint64_t deadline = snd_now_ms() + 20u;
    for (unsigned i = 0; i < 2000u; i++) {
        if (!(smmu_rd(g_dma.cb_base + 0x7f4) & 1u)) {
            return 0;
        }
        if (snd_now_ms() >= deadline) {
            break;
        }
        snd_delay_us(10);
    }
    return -1;
}

static int dma_save_write(uint32_t off, uint64_t value, uint32_t wide) {
    if (g_dma.saved_count ==
        sizeof(g_dma.saved) / sizeof(g_dma.saved[0])) {
        return -1;
    }
    g_dma.saved[g_dma.saved_count].off = off;
    g_dma.saved[g_dma.saved_count].wide = wide;
    g_dma.saved[g_dma.saved_count].old =
        wide ? smmu_rd64(off) : smmu_rd(off);
    g_dma.saved_count++;
    if (off >= g_dma.cb_base && off < g_dma.cb_base + 4096u) {
        g_dma.bank_touched = 1;
    }
    if (wide) {
        smmu_wr64(off, value);
    } else {
        smmu_wr(off, (uint32_t)value);
    }
    return 0;
}

static void dma_restore_partial(void) {
    if (g_dma.va && g_dma.saved_count) {
        if (g_dma.published) {
            smmu_wr(0x800 + 4 * g_dma.smr, g_dma.old_smr);
        }
        if (g_dma.bank_touched) {
            smmu_wr(g_dma.cb_base, 0);
            (void)smmu_sync();
        }
        while (g_dma.saved_count) {
            unsigned i = --g_dma.saved_count;
            if (g_dma.saved[i].wide) {
                smmu_wr64(g_dma.saved[i].off, g_dma.saved[i].old);
            } else {
                smmu_wr(g_dma.saved[i].off, (uint32_t)g_dma.saved[i].old);
            }
        }
        if (g_dma.published) {
            smmu_wr(0xc00 + 4 * g_dma.smr, g_dma.old_s2cr);
        }
        g_dma.published = 0;
        g_dma.bank_touched = 0;
    }
}

static int dma_acquire(void) {
    static const uint8_t bits[] = {32, 36, 40, 42, 44, 48};
    if (g_dma.ready) {
        return 0;
    }
    if (g_dma.attempted) {
        return -1;
    }
    g_dma.attempted = 1;
    long smmu = mk_map_device(APPS_SMMU_PA, APPS_SMMU_SIZE);
    if (smmu <= 0) {
        snd_log("[snd] APPS SMMU map failed\n");
        return -1;
    }
    g_dma.va = (uintptr_t)smmu;
    uint32_t id0 = smmu_rd(0x20), id1 = smmu_rd(0x24), id2 = smmu_rd(0x28);
    uint32_t scr0 = smmu_rd(0);
    unsigned shift = (id1 >> 31) ? 16 : 12;
    unsigned pages = 1u << (((id1 >> 28) & 7u) + 1u);
    unsigned banks = id1 & 255u;
    unsigned routes = id0 & 255u;
    unsigned first_bank = (id1 >> 16) & 255u;
    snd_log("[snd] APPS SMMU id=%x,%x,%x scr0=%x\n", id0, id1, id2, scr0);
    if (!(id0 & (1u << 30)) || !(id0 & (1u << 27)) || !banks || !routes ||
        !(id2 & (1u << 12)) || (id2 & 15u) > 5 || ((id2 >> 4) & 15u) > 5 ||
        ((id2 >> 8) & 15u) > 5 || (scr0 & 9u) ||
        ((uint64_t)(pages + banks) << shift) > APPS_SMMU_SIZE) {
        snd_log("[snd] unsupported APPS SMMU geometry\n");
        return -1;
    }
    unsigned min_idx = (id2 & 15u) < ((id2 >> 4) & 15u) ? id2 & 15u
                                                         : (id2 >> 4) & 15u;
    g_dma.bits = bits[min_idx];
    uint8_t reserved[256];
    memset(reserved, 0, sizeof(reserved));
    g_dma.smr = routes;
    /* A previous process may have exited while its SMMU translation for the
     * audio SID was still installed.  Reclaim matching entries and quiesce
     * the old context bank before allocating a fresh mapping. */
    for (unsigned i = 0; i < routes; i++) {
        uint32_t smr = smmu_rd(0x800 + 4 * i);
        if (!(smr & SND_SMR_VALID) ||
            ((smr ^ SND_DMA_SID) & ~((smr >> 16) & 0x7fffu) & 0x7fffu)) {
            continue;
        }
        uint32_t s2cr = smmu_rd(0xc00 + 4 * i);
        snd_log("[snd] reclaiming stale audio SMR=%u S2CR=%x\n", i, s2cr);
        smmu_wr(0x800 + 4 * i, 0);
        smmu_wr(0xc00 + 4 * i, 0);
        if (((s2cr >> 16) & 3u) == 0) {
            unsigned old_cb = s2cr & 255u;
            if (old_cb >= first_bank && old_cb < banks) {
                g_dma.cb = old_cb;
                g_dma.cb_base = (pages + old_cb) << shift;
                smmu_wr(g_dma.cb_base, 0);
                (void)smmu_sync();
            }
        }
    }
    snd_barrier();
    for (unsigned i = 0; i < routes; i++) {
        uint32_t smr = smmu_rd(0x800 + 4 * i);
        uint32_t s2cr = smmu_rd(0xc00 + 4 * i);
        if (smr & SND_SMR_VALID) {
            if (((s2cr >> 16) & 3u) == 0) {
                reserved[s2cr & 255u] = 1;
            }
            if (!((smr ^ SND_DMA_SID) &
                  ~((smr >> 16) & 0x7fffu) & 0x7fffu)) {
                snd_log("[snd] audio SID overlaps existing SMR=%u\n", i);
                return -1;
            }
        } else if (g_dma.smr == routes) {
            g_dma.smr = i;
        }
    }
    if (g_dma.smr == routes) {
        snd_log("[snd] no free SMR\n");
        return -1;
    }
    for (g_dma.cb = first_bank; g_dma.cb < banks; g_dma.cb++) {
        if (!reserved[g_dma.cb] &&
            !(smmu_rd((pages + g_dma.cb) << shift) & 1u)) {
            break;
        }
    }
    if (g_dma.cb == banks) {
        snd_log("[snd] no free context bank\n");
        return -1;
    }
    g_dma.gr1 = 1u << shift;
    g_dma.cb_base = (pages + g_dma.cb) << shift;
    g_dma.old_smr = smmu_rd(0x800 + 4 * g_dma.smr);
    g_dma.old_s2cr = smmu_rd(0xc00 + 4 * g_dma.smr);
    for (unsigned i = 0; i < SND_DMA_PAGES; i++) {
        uint32_t size = i == 3 ? SND_BUFFER_BYTES : 4096u;
        long va = mk_dma_alloc(size, 4096u);
        long pa = va > 0 ? mk_phys((const void *)(uintptr_t)va) : -1;
        if (va <= 0 || pa <= 0 || ((uint64_t)pa & 4095u) ||
            (uint64_t)pa >= (1ULL << g_dma.bits) ||
            size > (1ULL << g_dma.bits) - (uint64_t)pa) {
            snd_log("[snd] dma page %u alloc failed va=%ld pa=%ld\n", i, va,
                    pa);
            return -1;
        }
        g_dma.pages[i].ref = (uint64_t)va;
        g_dma.pages[i].va = (uint64_t)va;
        g_dma.pages[i].pa = (uint64_t)pa;
        g_dma.pages[i].size = size;
        memset((void *)(uintptr_t)va, 0, size);
    }
    uint64_t *root = (uint64_t *)(uintptr_t)g_dma.pages[0].va;
    uint64_t *middle = (uint64_t *)(uintptr_t)g_dma.pages[1].va;
    uint64_t *leaf = (uint64_t *)(uintptr_t)g_dma.pages[2].va;
    root[SND_DMA_IOVA >> 30] = g_dma.pages[1].pa | 3ULL;
    middle[(SND_DMA_IOVA >> 21) & 511u] = g_dma.pages[2].pa | 3ULL;
    for (unsigned i = 0; i < SND_BUFFER_BYTES / 4096u; i++) {
        leaf[i] = (g_dma.pages[3].pa + 4096ULL * i) | 0xe43ULL |
                  (3ULL << 53);
    }
    snd_barrier();
    uint64_t ttbr = g_dma.pages[0].pa | ((uint64_t)(g_dma.cb + 1) << 48);
    uint32_t base = g_dma.cb_base;
    if (dma_save_write(g_dma.gr1 + 4 * g_dma.cb, 0x1f300, 0) ||
        dma_save_write(g_dma.gr1 + 0x800 + 4 * g_dma.cb, 1, 0) ||
        dma_save_write(base + 0x10, (7u << 15) | (1u << 4) | (id2 & 15u),
                       0) ||
        dma_save_write(base + 0x30, (1u << 23) | (2u << 12) | 32u, 0) ||
        dma_save_write(base + 0x20, ttbr, 1) ||
        dma_save_write(base + 0x28, (uint64_t)(g_dma.cb + 1) << 48, 1) ||
        dma_save_write(base + 0x38, 0x44, 0) ||
        dma_save_write(base + 0x3c, 0, 0) || smmu_sync() != 0 ||
        dma_save_write(base, 0x27, 0)) {
        snd_log("[snd] SMMU context program failed\n");
        dma_restore_partial();
        return -1;
    }
    g_dma.published = 1;
    smmu_wr(0xc00 + 4 * g_dma.smr, g_dma.cb);
    smmu_wr(0x800 + 4 * g_dma.smr, SND_SMR_VALID | SND_DMA_SID);
    snd_barrier();
    g_dma.ready = 1;
    snd_log("[snd] PCM SMMU mapped SID=%x CB=%u SMR=%u iova=%x pa=%llx\n",
            SND_DMA_SID, g_dma.cb, g_dma.smr, SND_DMA_IOVA,
            (unsigned long long)g_dma.pages[3].pa);
    return 0;
}

void snd_pcm_dma_published(void) { snd_barrier(); }
void *snd_pcm_buffer(void) {
    return g_dma.ready ? (void *)(uintptr_t)g_dma.pages[3].va : 0;
}
uint32_t snd_pcm_handle(void) { return g_dma.map_handle; }

int snd_pcm_dma_release(void) {
    if (!g_dma.ready) {
        return 0;
    }
    dma_restore_partial();
    g_dma.ready = 0;
    return 0;
}

static uint32_t pcm_map_packet(uint8_t p[44], unsigned step, uint32_t token) {
    uint32_t size = step ? 28u : 44u;
    memset(p, 0, 44);
    snd_put32(p, (size << 8) | 0x60);
    snd_put32(p + 4, 0x302);
    snd_put32(p + 8, 0x10000000u);
    snd_put32(p + 12, 1);
    snd_put32(p + 16, token);
    snd_put32(p + 20, step ? 0x0100100du : 0x0100100cu);
    if (step) {
        snd_put32(p + 24, g_dma.map_handle);
    } else {
        snd_put16(p + 24, 3);
        snd_put16(p + 26, 1);
        snd_put32(p + 32, SND_DMA_IOVA);
        snd_put32(p + 36, SND_DMA_DSP_HI);
        snd_put32(p + 40, SND_BUFFER_BYTES);
    }
    return size;
}

void snd_pcm_receive(const uint8_t *p, uint32_t bytes) {
    if (!g_dma.map_waiting || g_dma.map_response || !p || bytes < 24) {
        return;
    }
    uint32_t h = snd_le32(p);
    uint32_t hdr = ((h >> 4) & 15u) * 4u;
    if ((h & 15u) || hdr < 24 || hdr > bytes || (h >> 8) != bytes ||
        (snd_le32(p + 4) & SND_GPR_DOMAIN_MASK) != 0x203 ||
        snd_le32(p + 8) != 1 || snd_le32(p + 12) != 0x10000000u ||
        snd_le32(p + 16) != g_dma.map_token) {
        return;
    }
    uint32_t op = snd_le32(p + 20);
    if (!g_dma.map_step && op == 0x02001001u && bytes - hdr == 4u) {
        g_dma.map_handle = snd_le32(p + hdr);
        if (g_dma.map_handle) {
            g_dma.map_response = 1;
        }
    } else if (op == SND_BASIC_RSP && bytes - hdr >= 8u &&
               snd_le32(p + hdr) ==
                   (g_dma.map_step ? 0x0100100du : 0x0100100cu)) {
        g_dma.map_status = snd_le32(p + hdr + 4);
        if (g_dma.map_step || g_dma.map_status) {
            g_dma.map_response = g_dma.map_status ? -1 : 1;
        }
    }
}

int snd_pcm_map_begin(void) {
    if (g_dma.mapped) {
        return -1;
    }
    g_dma.mapped = 1;
    g_dma.map_token = 0x400;
    g_dma.map_step = 0;
    g_dma.map_response = 0;
    g_dma.map_waiting = 0;
    g_dma.map_handle = 0;
    g_dma.map_status = 0;
    g_dma.map_deadline = snd_now_ms() + 5000u;
    return 0;
}

int snd_pcm_map_poll(void) {
    if (g_dma.map_handle && g_dma.map_response > 0 &&
        g_dma.map_step == 0) {
        g_dma.map_response = 0;
        g_dma.map_waiting = 0;
        return 0;
    }
    if (!g_dma.ready) {
        if (dma_acquire() != 0) {
            return -1;
        }
    }
    uint64_t now = snd_now_ms();
    if (g_dma.map_waiting) {
        if (!g_dma.map_response) {
            if (now < g_dma.map_deadline) {
                return 1;
            }
            snd_log("[snd] PCM map timeout token=%u\n", g_dma.map_token);
            return -1;
        }
        if (g_dma.map_response < 0) {
            return -1;
        }
        g_dma.map_waiting = 0;
        g_dma.map_response = 0;
        return 0;
    }
    uint8_t packet[44];
    uint32_t bytes = pcm_map_packet(packet, g_dma.map_step, g_dma.map_token);
    int rc = snd_transport_send(0, packet, bytes);
    if (rc < 0) {
        return -1;
    }
    if (rc > 0) {
        if (now >= g_dma.map_deadline) {
            snd_log("[snd] PCM map TX timeout\n");
            return -1;
        }
        return 1;
    }
    g_dma.map_waiting = 1;
    g_dma.map_response = 0;
    g_dma.map_deadline = now + 5000u;
    return 1;
}

/* ---- persistent PCM playback ring -------------------------------------- */

enum {
    PB_NONE = 0,
    PB_LPASS,
    PB_GRAPH,
    PB_MAP,
    PB_PREPARE,
    PB_GAIN,
    PB_START,
    PB_ACTIVE,
    PB_VOLUME,
    PB_STOP,
    PB_FLUSH,
    PB_FAILED,
};

enum { SLOT_FREE = 0, SLOT_QUEUED = 1, SLOT_DSP = 2 };

#define PB_TIMEOUT_MS 5000u

static struct {
    unsigned phase;
    unsigned ready;
    unsigned accepting;
    unsigned running;
    unsigned may_run;
    unsigned amps;
    unsigned confirmed;
    unsigned fault;
    unsigned volume;
    unsigned applied_volume;
    unsigned write_at;
    unsigned send_at;
    unsigned request;
    unsigned ticket;
    unsigned completed_ticket;
    unsigned control_result;
    uint32_t control_seq;
    uint32_t data_seq;
    uint32_t submitted;
    uint32_t completed;
    uint64_t last_activity;
    snd_pcm_slot_t slot[SND_SLOTS];
    uint8_t *buffer;
    unsigned cmd_waiting;
    unsigned cmd_built;
    unsigned cmd_bytes;
    int cmd_response;
    unsigned cmd_volume;
    uint32_t cmd_token;
    uint32_t cmd_opcode;
    uint32_t cmd_status;
    uint64_t cmd_deadline;
    uint8_t packet[SND_GRAPH_PACKET_BYTES];
} g_pb;

int snd_playback_begin(void) {
    if (g_pb.phase) {
        return -1;
    }
    memset(&g_pb, 0, sizeof(g_pb));
    g_pb.control_seq = 0x1000;
    g_pb.volume = SND_VOLUME_DEFAULT;
    g_pb.applied_volume = 0xffffffffu;
    if (snd_lpass_begin() != 0) {
        return -1;
    }
    g_pb.phase = PB_LPASS;
    return 0;
}

int snd_playback_write(const void *data, uint32_t bytes) {
    if (!data || !bytes || (bytes & 3u)) {
        return -1;
    }
    if (bytes > SND_PERIOD_BYTES) {
        bytes = SND_PERIOD_BYTES;
    }
    unsigned at = g_pb.write_at;
    if (!g_pb.ready || !g_pb.accepting || g_pb.fault ||
        g_pb.slot[at].state != SLOT_FREE) {
        return 0;
    }
    uint8_t *target = g_pb.buffer + (size_t)at * SND_PERIOD_BYTES;
    memcpy(target, data, bytes);
    g_pb.slot[at].bytes = bytes;
    g_pb.slot[at].state = SLOT_QUEUED;
    g_pb.write_at = (at + 1u) % SND_SLOTS;
    return (int)bytes;
}

int snd_playback_volume(unsigned percent) {
    if (percent > SND_VOLUME_MAX || g_pb.fault) {
        return -1;
    }
    g_pb.volume = percent;
    return 0;
}

uint32_t snd_playback_volume_get(void) { return g_pb.volume; }

unsigned snd_playback_queued(void) {
    unsigned n = 0;
    for (unsigned i = 0; i < SND_SLOTS; i++) {
        if (g_pb.slot[i].state != SLOT_FREE) {
            n++;
        }
    }
    return n;
}

int snd_playback_drain(void) {
    if (!g_pb.ready || g_pb.fault) {
        return 3;
    }
    if (snd_playback_queued() != 0) {
        return 2;
    }
    uint64_t now = snd_now_ms();
    if (g_pb.last_activity &&
        (now < g_pb.last_activity ||
         now - g_pb.last_activity < 65u)) {
        return 2;
    }
    return 1;
}

int snd_playback_stop(void) {
    if (g_pb.phase != PB_ACTIVE) {
        return 0;
    }
    g_pb.request = 2;
    g_pb.accepting = 0;
    g_pb.ticket++;
    if (g_pb.amps) {
        if (snd_lpass_enable(0) != 0) {
            return -1;
        }
        g_pb.amps = 0;
    }
    return 0;
}

static void playback_fail(const char *why) {
    if (!g_pb.fault) {
        snd_log("[snd] playback fault: %s phase=%u opcode=%x status=%x\n", why,
                g_pb.phase, g_pb.cmd_opcode, g_pb.cmd_status);
    }
    g_pb.fault = 1;
    g_pb.ready = 0;
    g_pb.accepting = 0;
    if (g_pb.amps) {
        (void)snd_lpass_enable(0);
        g_pb.amps = 0;
    }
    g_pb.phase = PB_FAILED;
}

static int playback_build_command(unsigned phase, uint32_t token,
                                  uint32_t *opcode_out, uint32_t *bytes_out) {
    unsigned graph_step;
    uint32_t opcode;
    if (phase == PB_GAIN || phase == PB_VOLUME) {
        graph_step = 3;
        opcode = 0; /* step 3 keeps 0x01001006 */
    } else {
        graph_step = 7;
        opcode = phase == PB_PREPARE ? 0x01001001u
                 : phase == PB_START ? 0x01001002u
                 : phase == PB_STOP  ? 0x01001003u
                 : phase == PB_FLUSH ? 0x01001005u
                                     : 0x01001004u;
    }
    uint32_t bytes = snd_graph_packet(g_pb.packet, sizeof(g_pb.packet),
                                      graph_step, token);
    if (!bytes) {
        return -1;
    }
    if (phase == PB_GAIN || phase == PB_VOLUME) {
        g_pb.cmd_volume = g_pb.volume;
        snd_put16(g_pb.packet + 56,
                  (uint16_t)(g_pb.cmd_volume * 0x2000u / SND_VOLUME_MAX));
    } else {
        snd_put32(g_pb.packet + 20, opcode);
    }
    *opcode_out = snd_le32(g_pb.packet + 20);
    *bytes_out = bytes;
    return 0;
}

static int playback_command(unsigned phase) {
    uint64_t now = snd_now_ms();
    if (!g_pb.cmd_waiting) {
        if (!g_pb.cmd_built) {
            uint32_t opcode = 0;
            uint32_t bytes = 0;
            uint32_t token = ++g_pb.control_seq;
            if (playback_build_command(phase, token, &opcode, &bytes) != 0) {
                return -1;
            }
            g_pb.cmd_token = token;
            g_pb.cmd_opcode = opcode;
            g_pb.cmd_bytes = bytes;
            g_pb.cmd_status = 0;
            g_pb.cmd_built = 1;
            g_pb.cmd_deadline = now + PB_TIMEOUT_MS;
        }
        int rc = snd_transport_send(0, g_pb.packet, g_pb.cmd_bytes);
        if (rc < 0) {
            return -1;
        }
        if (rc > 0) {
            if (now < g_pb.cmd_deadline) {
                return 1;
            }
            return -1;
        }
        g_pb.cmd_built = 0;
        g_pb.cmd_waiting = 1;
        g_pb.cmd_response = 0;
        if (g_pb.cmd_opcode == 0x01001002u) {
            g_pb.may_run = 1;
        }
        snd_log("[snd] playback cmd sent op=%x token=%u\n", g_pb.cmd_opcode,
                g_pb.cmd_token);
        return 1;
    }
    if (!g_pb.cmd_response) {
        if (now < g_pb.cmd_deadline) {
            return 1;
        }
        snd_log("[snd] playback cmd timeout op=%x token=%u\n", g_pb.cmd_opcode,
                g_pb.cmd_token);
        return -1;
    }
    int ok = g_pb.cmd_response > 0;
    snd_log("[snd] playback cmd reply op=%x token=%u status=%x\n",
            g_pb.cmd_opcode, g_pb.cmd_token, g_pb.cmd_status);
    g_pb.cmd_waiting = 0;
    g_pb.cmd_response = 0;
    return ok ? 0 : -1;
}

static int playback_submit(void) {
    for (unsigned sent = 0; sent < SND_SLOTS; sent++) {
        unsigned at = g_pb.send_at;
        if (g_pb.request || g_pb.slot[at].state != SLOT_QUEUED) {
            break;
        }
        uint32_t length = g_pb.slot[at].bytes;
        if (++g_pb.data_seq >= 0x80000000u) {
            return -1;
        }
        uint32_t token = 0x80000000u | g_pb.data_seq;
        g_pb.slot[at].token = token;
        g_pb.slot[at].deadline = snd_now_ms() + PB_TIMEOUT_MS;
        g_pb.slot[at].state = SLOT_DSP;
        uint8_t p[68];
        memset(p, 0, sizeof(p));
        snd_put32(p, (sizeof(p) << 8) | 0x60);
        snd_put32(p + 4, 0x302);
        snd_put32(p + 8, 0x10000000u);
        snd_put32(p + 12, 0x6001u);
        snd_put32(p + 16, token);
        snd_put32(p + 20, 0x0400100au);
        snd_put32(p + 24, SND_DMA_IOVA + at * SND_PERIOD_BYTES);
        snd_put32(p + 28, SND_DMA_DSP_HI);
        snd_put32(p + 32, g_dma.map_handle);
        snd_put32(p + 36, length);
        snd_pcm_dma_published();
        int rc = snd_transport_send(0, p, sizeof(p));
        if (rc > 0) {
            g_pb.slot[at].state = SLOT_QUEUED;
            break;
        }
        if (rc < 0) {
            g_pb.slot[at].state = SLOT_QUEUED;
            return -1;
        }
        g_pb.send_at = (at + 1u) % SND_SLOTS;
        g_pb.submitted++;
        g_pb.last_activity = snd_now_ms();
    }
    return 0;
}

void snd_playback_receive(const uint8_t *p, uint32_t bytes) {
    if (!p || bytes < 24) {
        return;
    }
    uint32_t h = snd_le32(p);
    uint32_t hdr = ((h >> 4) & 15u) * 4u;
    if ((h & 15u) || hdr < 24 || hdr > bytes || (h >> 8) != bytes ||
        (snd_le32(p + 4) & SND_GPR_DOMAIN_MASK) != 0x203) {
        return;
    }
    uint32_t op = snd_le32(p + 20);
    uint32_t token = snd_le32(p + 16);
    if (op == 0x05001004u && bytes - hdr == 32u &&
        snd_le32(p + 8) == 0x6001u && snd_le32(p + 12) == 0x10000000u) {
        for (unsigned i = 0; i < SND_SLOTS; i++) {
            if (g_pb.slot[i].state != SLOT_DSP ||
                g_pb.slot[i].token != token) {
                continue;
            }
            if (snd_le32(p + hdr) !=
                    SND_DMA_IOVA + i * SND_PERIOD_BYTES ||
                snd_le32(p + hdr + 4) != SND_DMA_DSP_HI ||
                snd_le32(p + hdr + 8) != g_dma.map_handle ||
                snd_le32(p + hdr + 16) || snd_le32(p + hdr + 20) ||
                snd_le32(p + hdr + 24)) {
                break;
            }
            if (snd_le32(p + hdr + 12) || snd_le32(p + hdr + 28)) {
                g_pb.fault = 1;
                g_pb.accepting = 0;
            } else {
                g_pb.slot[i].state = SLOT_FREE;
                g_pb.confirmed = 1;
                g_pb.completed++;
                g_pb.last_activity = snd_now_ms();
                if (g_pb.completed <= 4u ||
                    !(g_pb.completed % 128u)) {
                    snd_log("[snd] PCM completed token=%u bytes=%u total=%u\n",
                            token, g_pb.slot[i].bytes, g_pb.completed);
                }
            }
            break;
        }
        return;
    }
    if (g_pb.cmd_waiting && !g_pb.cmd_response && token == g_pb.cmd_token &&
        op == SND_BASIC_RSP && bytes - hdr >= 8u &&
        (snd_le32(p + 8) == 1 ||
         ((g_pb.phase == PB_GAIN || g_pb.phase == PB_VOLUME) &&
          snd_le32(p + 8) == 0x6004u)) &&
        snd_le32(p + 12) == 1 &&
        snd_le32(p + hdr) == g_pb.cmd_opcode) {
        g_pb.cmd_status = snd_le32(p + hdr + 4);
        g_pb.cmd_response = g_pb.cmd_status ? -1 : 1;
    }
}

int snd_playback_poll(void) {
    if (!g_pb.phase || g_pb.phase == PB_FAILED) {
        return -1;
    }
    uint64_t now = snd_now_ms();
    int rc = 0;
    switch (g_pb.phase) {
    case PB_LPASS:
        rc = snd_lpass_poll();
        if (rc < 0) {
            playback_fail("lpass");
            break;
        }
        if (!rc) {
            if (snd_graph_begin() != 0) {
                playback_fail("graph begin");
                break;
            }
            g_pb.phase = PB_GRAPH;
        }
        break;
    case PB_GRAPH:
        rc = snd_graph_poll();
        if (rc < 0) {
            playback_fail("graph config");
            break;
        }
        if (!rc) {
            if (snd_pcm_map_begin() != 0) {
                playback_fail("pcm map begin");
                break;
            }
            g_pb.phase = PB_MAP;
        }
        break;
    case PB_MAP:
        rc = snd_pcm_map_poll();
        if (rc < 0) {
            playback_fail("pcm map");
            break;
        }
        if (!rc) {
            g_pb.buffer = (uint8_t *)snd_pcm_buffer();
            if (!g_dma.map_handle || !g_pb.buffer) {
                playback_fail("pcm map result");
                break;
            }
            g_pb.phase = PB_PREPARE;
        }
        break;
    case PB_PREPARE:
    case PB_GAIN:
    case PB_START:
    case PB_VOLUME:
    case PB_STOP:
    case PB_FLUSH: {
        if (g_pb.phase == PB_STOP && g_pb.request) {
            /* Stop is driven by the flush completion below. */
        }
        rc = playback_command(g_pb.phase);
        if (rc < 0) {
            playback_fail("command");
            break;
        }
        if (rc) {
            break;
        }
        if (g_pb.phase == PB_PREPARE) {
            g_pb.phase = PB_GAIN;
        } else if (g_pb.phase == PB_GAIN) {
            g_pb.applied_volume = g_pb.cmd_volume;
            g_pb.phase = PB_START;
        } else if (g_pb.phase == PB_VOLUME) {
            g_pb.applied_volume = g_pb.cmd_volume;
            g_pb.phase = PB_ACTIVE;
        } else if (g_pb.phase == PB_START) {
            g_pb.running = 1;
            g_pb.confirmed = 0;
            g_pb.ready = 1;
            g_pb.accepting = g_pb.request ? 0u : 1u;
            g_pb.phase = PB_ACTIVE;
            snd_log("[snd] PCM ready 48000Hz S16_LE stereo\n");
        } else if (g_pb.phase == PB_STOP) {
            g_pb.running = 0;
            g_pb.may_run = 0;
            g_pb.phase = PB_FLUSH;
        } else if (g_pb.phase == PB_FLUSH) {
            memset(g_pb.slot, 0, sizeof(g_pb.slot));
            g_pb.write_at = 0;
            g_pb.send_at = 0;
            g_pb.completed_ticket = g_pb.ticket;
            g_pb.control_result = 1;
            g_pb.request = 0;
            g_pb.accepting = 1;
            g_pb.phase = PB_ACTIVE;
        }
        break;
    }
    case PB_ACTIVE: {
        unsigned requested = g_pb.request;
        unsigned occupied = 0;
        for (unsigned i = 0; i < SND_SLOTS; i++) {
            if (g_pb.slot[i].state != SLOT_FREE) {
                occupied = 1;
            }
            if (g_pb.slot[i].state == SLOT_DSP &&
                now >= g_pb.slot[i].deadline) {
                g_pb.fault = 1;
            }
        }
        if (g_pb.fault) {
            playback_fail("slot timeout");
            break;
        }
        if (!requested && g_pb.running && g_pb.confirmed && occupied &&
            !g_pb.amps) {
            if (snd_lpass_enable(1) != 0) {
                playback_fail("PA enable");
                break;
            }
            g_pb.amps = 1;
        }
        if (requested) {
            if (!g_pb.running) {
                memset(g_pb.slot, 0, sizeof(g_pb.slot));
                g_pb.write_at = 0;
                g_pb.send_at = 0;
                g_pb.completed_ticket = g_pb.ticket;
                g_pb.control_result = 1;
                g_pb.request = 0;
                g_pb.accepting = 1;
                break;
            }
            if (g_pb.amps) {
                if (snd_lpass_enable(0) != 0) {
                    playback_fail("PA mute");
                    break;
                }
                g_pb.amps = 0;
            }
            g_pb.phase = PB_STOP;
        } else if (!g_pb.running &&
                   g_pb.slot[g_pb.send_at].state == SLOT_QUEUED) {
            g_pb.phase = PB_PREPARE;
        } else if (playback_submit() != 0) {
            playback_fail("submit");
        } else if (g_pb.ready && g_pb.volume != g_pb.applied_volume &&
                   !g_pb.cmd_waiting) {
            g_pb.phase = PB_VOLUME;
        } else if (g_pb.amps && !occupied && g_pb.last_activity &&
                   now >= g_pb.last_activity &&
                   now - g_pb.last_activity >= 250u) {
            if (snd_lpass_enable(0) != 0) {
                playback_fail("PA idle mute");
            } else {
                g_pb.amps = 0;
            }
        }
        break;
    }
    default:
        playback_fail("unknown phase");
        break;
    }
    return g_pb.phase == PB_FAILED ? -1 : 0;
}

void snd_playback_get_summary(audio_status_t *out) {
    if (!out) {
        return;
    }
    out->stage = g_pb.phase;
    out->ready = g_pb.ready && !g_pb.fault;
    out->failed = g_pb.fault;
    out->sample_rate = SND_PCM_RATE;
    out->channels = 2;
    out->bits = 16;
    out->period_bytes = SND_PERIOD_BYTES;
    out->buffer_bytes = SND_BUFFER_BYTES;
    out->submitted = g_pb.submitted;
    out->completed = g_pb.completed;
    out->queued = snd_playback_queued();
    out->volume = g_pb.volume;
    out->error = g_pb.fault ? -1 : 0;
}
