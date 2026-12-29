/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared-memory partition table, SMP2P mailbox, IPCC and Qualcomm GLINK
 * transport used to talk to the SC8280XP ADSP.
 */

#include "snd_internal.h"

#include <string.h>

/* ---- SMEM service partition table -------------------------------------- */

static int smem_part_valid(const snd_smem_part_t *part) {
    if (!part || !part->base || ((uintptr_t)part->base & 3u) ||
        part->size < 32u) {
        return 0;
    }
    const uint8_t *p = part->base;
    uint16_t h0 = snd_le16(p + 4);
    uint16_t h1 = snd_le16(p + 6);
    uint32_t size = snd_le32(p + 8);
    uint32_t free_u = *(const volatile uint32_t *)(p + 12);
    uint32_t free_c = *(const volatile uint32_t *)(p + 16);
    return snd_le32(p) == 0x54525024u &&
           ((h0 == 0 && h1 == 2) || (h0 == 2 && h1 == 0)) &&
           size == part->size && free_u >= 32u && !(free_u & 7u) &&
           free_u <= free_c && free_c <= size;
}

int snd_smem_partition(uint8_t *smem, uint32_t bytes, snd_smem_part_t *out) {
    if (!smem || !out || bytes < 4096u || ((uintptr_t)smem & 3u)) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    const uint8_t *pt = smem + bytes - 4096u;
    uint32_t count = snd_le32(pt + 8);
    if (snd_le32(pt) != 0x434f5424u || snd_le32(pt + 4) != 1u ||
        count > (4096u - 32u) / 48u) {
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = pt + 32u + 48u * i;
        uint16_t h0 = snd_le16(e + 12);
        uint16_t h1 = snd_le16(e + 14);
        if (!((h0 == 0 && h1 == 2) || (h0 == 2 && h1 == 0))) {
            continue;
        }
        uint32_t off = snd_le32(e);
        uint32_t size = snd_le32(e + 4);
        if ((off & 7u) || off > bytes - 4096u ||
            size > bytes - 4096u - off) {
            return -1;
        }
        uint32_t cacheline = snd_le32(e + 16);
        if (cacheline &&
            ((cacheline & (cacheline - 1u)) || cacheline > 4096u ||
             cacheline < 8u)) {
            return -1;
        }
        out->base = smem + off;
        out->size = size;
        out->offset = off;
        out->cacheline = cacheline;
        if (smem_part_valid(out)) {
            return 0;
        }
        memset(out, 0, sizeof(*out));
        return -1;
    }
    return 1;
}

int snd_smem_find(const snd_smem_part_t *part, uint16_t item, uint8_t **data,
                  uint32_t *bytes) {
    if (!data || !bytes) {
        return -1;
    }
    *data = 0;
    *bytes = 0;
    if (!smem_part_valid(part)) {
        return -1;
    }
    uint32_t end = *(volatile uint32_t *)(part->base + 12);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    for (uint32_t off = 32u; off < end;) {
        if (end - off < 16u) {
            return -1;
        }
        uint8_t *e = part->base + off;
        uint32_t size = snd_le32(e + 4);
        uint32_t pad = snd_le16(e + 8);
        uint32_t hdr = snd_le16(e + 10);
        if (snd_le16(e) != 0xa5a5u || (size & 7u) || pad > size ||
            hdr > end - off - 16u || size > end - off - 16u - hdr) {
            return -1;
        }
        if (snd_le16(e + 2) == item) {
            *data = e + 16u + hdr;
            *bytes = size - pad;
            return 0;
        }
        off += 16u + hdr + size;
    }
    /* Fall back to the firmware's reverse-grown free list. */
    uint32_t free_c = *(volatile uint32_t *)(part->base + 16);
    if (free_c < part->size) {
        uint32_t line = part->cacheline;
        if (!line) {
            return -1;
        }
        uint32_t header = (16u + line - 1u) & ~(line - 1u);
        if (header > part->size) {
            return -1;
        }
        for (uint32_t off = part->size - header; off > free_c;) {
            uint8_t *e = part->base + off;
            uint32_t size = snd_le32(e + 4);
            uint32_t pad = snd_le16(e + 8);
            if (snd_le16(e) != 0xa5a5u || !size || pad > size ||
                size > off - free_c) {
                return -1;
            }
            if (snd_le16(e + 2) == item) {
                *data = e - size;
                *bytes = size - pad;
                return 0;
            }
            if (size + header > off) {
                return -1;
            }
            off -= size + header;
        }
    }
    return 1;
}

int snd_smem_alloc(const snd_smem_part_t *part, uint16_t item, uint32_t bytes,
                   uint8_t **data) {
    uint32_t actual = 0;
    if (!data || !bytes || bytes > SND_FIFO_BYTES) {
        return -1;
    }
    int rc = snd_smem_find(part, item, data, &actual);
    if (rc <= 0) {
        return rc == 0 && actual == bytes ? 0 : -1;
    }
    uint32_t size = (bytes + 7u) & ~7u;
    uint32_t off = snd_le32(part->base + 12);
    uint32_t free_c = snd_le32(part->base + 16);
    if (16u + size > free_c - off) {
        return -1;
    }
    uint8_t *e = part->base + off;
    memset(e, 0, 16u + size);
    snd_put16(e, 0xa5a5u);
    snd_put16(e + 2, item);
    snd_put32(e + 4, size);
    snd_put16(e + 8, size - bytes);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    *(volatile uint32_t *)(part->base + 12) = off + 16u + size;
    *data = e + 16u;
    return 0;
}

int snd_smp2p_out(uint8_t *p, uint32_t bytes) {
    if (!p || bytes < 340u) {
        return -1;
    }
    memset(p, 0, 340u);
    snd_put32(p, 0x504d5324u);
    snd_put16(p + 10, 2);
    snd_put16(p + 12, 16);
    snd_put16(p + 14, 1);
    memcpy(p + 20, "master-kernel", 13);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    p[4] = 1;
    return 0;
}

int snd_smp2p_state(const uint8_t *p, uint32_t bytes, uint32_t *state) {
    if (!p || !state || bytes < 20u || snd_le32(p) != 0x504d5324u ||
        (p[4] != 1 && p[4] != 2) || snd_le16(p + 8) != 2 ||
        snd_le16(p + 10) != 0) {
        return -1;
    }
    uint32_t count = snd_le16(p + 14);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (count > 16u || count > snd_le16(p + 12) ||
        20u + count * 20u > bytes) {
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *entry = p + 20u + 20u * i;
        if (!memcmp(entry, "slave-kernel\0", 13)) {
            *state = *(const volatile uint32_t *)(entry + 16);
            return 0;
        }
    }
    return 1;
}

uint32_t snd_ipcc_take(uint32_t (*read)(void *),
                       void (*clear)(void *, uint32_t), void *context) {
    uint32_t signals = 0;
    for (unsigned i = 0; i < 32u; i++) {
        uint32_t id = read(context);
        if (id != 0x00030000u && id != 0x00030002u) {
            break;
        }
        clear(context, id);
        signals |= id == 0x00030002u ? 4u : 1u;
    }
    return signals;
}

/* ---- GLINK FIFO transport ---------------------------------------------- */

static uint32_t ring_used(uint32_t head, uint32_t tail, uint32_t size) {
    return head >= tail ? head - tail : size - tail + head;
}

static void ring_copy(uint8_t *ring, uint32_t size, uint32_t pos, void *data,
                      uint32_t bytes, int write) {
    uint8_t *p = (uint8_t *)data;
    for (uint32_t i = 0; i < bytes; i++) {
        if (write) {
            ring[pos] = p[i];
        } else {
            p[i] = ring[pos];
        }
        if (++pos == size) {
            pos = 0;
        }
    }
}

static int glink_indices_ok(const snd_glink_t *l) {
    if (!l || !l->desc || !l->tx || !l->rx ||
        l->fifo_bytes != SND_FIFO_BYTES) {
        return 0;
    }
    for (unsigned i = 0; i < 4u; i++) {
        if (l->desc[i] >= l->fifo_bytes || (l->desc[i] & 7u)) {
            return 0;
        }
    }
    return 1;
}

static int glink_send_frame(snd_glink_t *l, uint16_t cmd, uint16_t p1,
                            uint32_t p2, const void *payload, uint32_t bytes) {
    if (l->failed || !glink_indices_ok(l) ||
        bytes > l->fifo_bytes - 24u) {
        return -1;
    }
    uint32_t head = l->desc[1];
    uint32_t tail = l->desc[0];
    uint32_t n = (8u + bytes + 7u) & ~7u;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (l->fifo_bytes - ring_used(head, tail, l->fifo_bytes) - 16u < n) {
        return 1;
    }
    uint8_t header[8];
    uint8_t pad[8] = {0};
    snd_put16(header, cmd);
    snd_put16(header + 2, p1);
    snd_put32(header + 4, p2);
    ring_copy(l->tx, l->fifo_bytes, head, header, 8, 1);
    ring_copy(l->tx, l->fifo_bytes, (head + 8u) % l->fifo_bytes,
              (void *)payload, bytes, 1);
    ring_copy(l->tx, l->fifo_bytes,
              (head + 8u + bytes) % l->fifo_bytes, pad, n - 8u - bytes, 1);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    l->desc[1] = (head + n) % l->fifo_bytes;
    if (l->kick) {
        l->kick(l->context);
    }
    return 0;
}

static int glink_local_open(snd_glink_t *l) {
    if (!l->version_ack || l->open_sent) {
        return 0;
    }
    int rc = glink_send_frame(l, 2, 1, 10, "adsp_apps", 10);
    if (!rc) {
        l->open_sent = 1;
    }
    return rc;
}

int snd_glink_start(snd_glink_t *l) {
    if (!l || !glink_indices_ok(l)) {
        return -1;
    }
    l->features = 1;
    return glink_send_frame(l, 0, 1, 1, 0, 0);
}

int snd_glink_ready(const snd_glink_t *l) {
    return l && !l->failed && l->version_ack && l->open_ack &&
           l->remote_cid && l->advertised;
}

static int glink_advertise(snd_glink_t *l) {
    if (!l->open_ack || !l->remote_cid || l->advertised) {
        return 0;
    }
    uint8_t intents[SND_INTENTS * 8u];
    for (unsigned i = 0; i < SND_INTENTS; i++) {
        snd_put32(intents + 8u * i, SND_RX_BYTES);
        snd_put32(intents + 8u * i + 4, i + 1);
    }
    int rc = glink_send_frame(l, 5, 1, SND_INTENTS, intents, sizeof(intents));
    if (!rc) {
        l->advertised = 1;
    }
    return rc;
}

static int glink_bad(snd_glink_t *l) {
    l->failed = 1;
    return -1;
}

int snd_glink_poll(snd_glink_t *l) {
    if (!l || l->failed || !glink_indices_ok(l)) {
        return -1;
    }
    if (glink_local_open(l) < 0 || glink_advertise(l) < 0) {
        return -1;
    }
    for (unsigned budget = 0; budget < 64u; budget++) {
        uint32_t tail = l->desc[2];
        uint32_t head = l->desc[3];
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t avail = ring_used(head, tail, l->fifo_bytes);
        if (avail < 8u) {
            break;
        }
        uint8_t h[16];
        ring_copy(l->rx, l->fifo_bytes, tail, h, 8, 0);
        uint16_t cmd = snd_le16(h);
        uint16_t p1 = snd_le16(h + 2);
        uint32_t p2 = snd_le32(h + 4);
        uint32_t n = 8;
        uint32_t chunk = 0;
        uint32_t left = 0;
        l->last_cmd = cmd;
        l->last_p1 = p1;
        l->last_p2 = p2;
        if (avail >= 16u) {
            ring_copy(l->rx, l->fifo_bytes, tail, h, 16, 0);
        }
        if (cmd == 2) {
            uint32_t name_bytes = p2 & 0xffffu;
            if (!name_bytes || name_bytes > l->fifo_bytes - 16u) {
                return glink_bad(l);
            }
            n += (name_bytes + 7u) & ~7u;
        } else if (cmd == 5) {
            if (p2 > (l->fifo_bytes - 16u) / 8u) {
                return glink_bad(l);
            }
            n += p2 * 8u;
        } else if (cmd == 9 || cmd == 12) {
            if (avail < 16u) {
                break;
            }
            chunk = snd_le32(h + 8);
            left = snd_le32(h + 12);
            if (chunk > l->fifo_bytes - 24u) {
                return glink_bad(l);
            }
            n = (16u + chunk + 7u) & ~7u;
        } else if (cmd > 15u || cmd == 10u) {
            return glink_bad(l);
        }
        if (avail < n) {
            break;
        }
        /* Make sure every reply fits before consuming the RX frame. */
        if (l->fifo_bytes - ring_used(l->desc[1], l->desc[0], l->fifo_bytes) <
            256u) {
            break;
        }
        if (cmd == 0) {
            if (p1 != 1) {
                return glink_bad(l);
            }
            l->features &= p2;
            if (glink_send_frame(l, 1, 1, l->features, 0, 0)) {
                return glink_bad(l);
            }
        } else if (cmd == 1) {
            if (p1 != 1 || (p2 & ~1u)) {
                return glink_bad(l);
            }
            if (p2 == l->features) {
                l->version_ack = 1;
            } else {
                l->features &= p2;
                if (glink_send_frame(l, 0, 1, l->features, 0, 0)) {
                    return glink_bad(l);
                }
            }
        } else if (cmd == 2) {
            char name[65] = {0};
            uint32_t name_bytes = p2 & 0xffffu;
            uint32_t copied =
                name_bytes < sizeof(name) ? name_bytes : sizeof(name) - 1u;
            uint8_t terminator = 0xff;
            ring_copy(l->rx, l->fifo_bytes, (tail + 8u) % l->fifo_bytes, name,
                      copied, 0);
            ring_copy(l->rx, l->fifo_bytes,
                      (tail + 7u + name_bytes) % l->fifo_bytes, &terminator, 1,
                      0);
            if (!p1 || terminator) {
                return glink_bad(l);
            }
            if (l->channel) {
                l->channel(l->context, name);
            }
            if (name_bytes == 10u && !memcmp(name, "adsp_apps", 10)) {
                if (l->remote_cid && l->remote_cid != p1) {
                    return glink_bad(l);
                }
                l->remote_cid = p1;
                if (glink_send_frame(l, 4, p1, 0, 0, 0)) {
                    return glink_bad(l);
                }
            }
        } else if (cmd == 4 && p1 == 1) {
            if (!l->open_sent) {
                return glink_bad(l);
            }
            l->open_ack = 1;
        } else if (cmd == 5 && p1 == l->remote_cid) {
            l->intent_requested = 0;
            for (uint32_t i = 0; i < p2; i++) {
                uint8_t b[8];
                ring_copy(l->rx, l->fifo_bytes,
                          (tail + 8u + 8u * i) % l->fifo_bytes, b, 8, 0);
                uint32_t size = snd_le32(b);
                uint32_t id = snd_le32(b + 4);
                if (!size) {
                    return glink_bad(l);
                }
                unsigned slot = SND_REMOTE_INTENTS;
                for (unsigned j = 0; j < SND_REMOTE_INTENTS; j++) {
                    if (l->intents[j].size && l->intents[j].id == id) {
                        if (l->intents[j].busy) {
                            return glink_bad(l);
                        }
                        slot = j;
                        break;
                    }
                }
                if (slot == SND_REMOTE_INTENTS) {
                    for (unsigned j = 0; j < SND_REMOTE_INTENTS; j++) {
                        if (!l->intents[j].size) {
                            slot = j;
                            break;
                        }
                    }
                }
                if (slot == SND_REMOTE_INTENTS) {
                    unsigned smallest = SND_REMOTE_INTENTS;
                    for (unsigned j = 0; j < SND_REMOTE_INTENTS; j++) {
                        if (!l->intents[j].busy &&
                            l->intents[j].size < size &&
                            (smallest == SND_REMOTE_INTENTS ||
                             l->intents[j].size <
                                 l->intents[smallest].size)) {
                            smallest = j;
                        }
                    }
                    slot = smallest;
                }
                if (slot < SND_REMOTE_INTENTS) {
                    l->intents[slot].id = id;
                    l->intents[slot].size = size;
                    l->intents[slot].busy = 0;
                }
            }
        } else if ((cmd == 6 || cmd == 14) && p1 == l->remote_cid) {
            for (unsigned i = 0; i < SND_REMOTE_INTENTS; i++) {
                if (!l->intents[i].size || l->intents[i].id != p2) {
                    continue;
                }
                if (!l->intents[i].busy) {
                    return glink_bad(l);
                }
                if (cmd == 6) {
                    l->intents[i].size = 0;
                }
                l->intents[i].busy = 0;
                break;
            }
        } else if (cmd == 7 && p1 == l->remote_cid) {
            if (glink_send_frame(l, 8, 1, 0, 0, 0)) {
                return glink_bad(l);
            }
        } else if ((cmd == 9 || cmd == 12) && p1 == l->remote_cid) {
            if (!p2 || p2 > SND_INTENTS) {
                return glink_bad(l);
            }
            unsigned i = p2 - 1u;
            if ((cmd == 9 && l->received[i]) ||
                (cmd == 12 && (!l->received[i] ||
                               l->remaining[i] != chunk + (uint64_t)left)) ||
                chunk > SND_RX_BYTES - l->received[i] ||
                left > SND_RX_BYTES - l->received[i] - chunk) {
                return glink_bad(l);
            }
            ring_copy(l->rx, l->fifo_bytes, (tail + 16u) % l->fifo_bytes,
                      l->message[i] + l->received[i], chunk, 0);
            l->received[i] += chunk;
            l->remaining[i] = left;
            if (!left) {
                if (l->receive) {
                    l->receive(l->context, l->message[i], l->received[i]);
                }
                l->received[i] = 0;
                l->rx_packets++;
                if (glink_send_frame(l, (l->features & 1u) ? 14 : 6, 1, p2, 0,
                                     0)) {
                    return glink_bad(l);
                }
                if (!(l->features & 1u)) {
                    uint8_t b[8];
                    snd_put32(b, SND_RX_BYTES);
                    snd_put32(b + 4, p2);
                    if (glink_send_frame(l, 5, 1, 1, b, 8)) {
                        return glink_bad(l);
                    }
                }
            }
        } else if (cmd == 3) {
            if (glink_send_frame(l, 11, p1, 0, 0, 0)) {
                return glink_bad(l);
            }
            if (p1 == l->remote_cid) {
                return glink_bad(l);
            }
        } else if (cmd == 13 && l->kick) {
            l->kick(l->context);
        }
        __atomic_thread_fence(__ATOMIC_RELEASE);
        l->desc[2] = (tail + n) % l->fifo_bytes;
        if (l->kick) {
            l->kick(l->context);
        }
        if (glink_local_open(l) < 0 || glink_advertise(l) < 0) {
            return glink_bad(l);
        }
    }
    if (glink_local_open(l) < 0 || glink_advertise(l) < 0) {
        return glink_bad(l);
    }
    return 0;
}

int snd_glink_send(snd_glink_t *l, const void *data, uint32_t bytes) {
    static uint8_t packet[8200];
    if (!snd_glink_ready(l) || !data || !bytes || bytes > 8192u) {
        return -1;
    }
    for (unsigned i = 0; i < SND_REMOTE_INTENTS; i++) {
        snd_intent_t *r = &l->intents[i];
        if (!r->size || r->busy || r->size < bytes) {
            continue;
        }
        snd_put32(packet, bytes);
        snd_put32(packet + 4, 0);
        memcpy(packet + 8, data, bytes);
        int rc = glink_send_frame(l, 9, 1, r->id, packet, bytes + 8u);
        if (!rc) {
            r->busy = 1;
            l->tx_packets++;
        }
        return rc;
    }
    if (!l->intent_requested) {
        int rc = glink_send_frame(l, 7, 1, bytes, 0, 0);
        if (rc < 0) {
            return -1;
        }
        if (!rc) {
            l->intent_requested = 1;
        }
        return rc;
    }
    return 1;
}

uint32_t snd_spf_request(uint8_t packet[40], uint32_t token) {
    memset(packet, 0, 40);
    snd_put32(packet, (40u << 8) | (6u << 4));
    snd_put32(packet + 4, 2u | (3u << 8));
    snd_put32(packet + 8, 1);
    snd_put32(packet + 12, 1);
    snd_put32(packet + 16, token);
    snd_put32(packet + 20, SND_GET_SPF_STATE);
    return 40;
}

int snd_spf_response(const uint8_t *p, uint32_t bytes, uint32_t token,
                     uint32_t *state) {
    if (!p || !state || bytes < 24u) {
        return -1;
    }
    uint32_t h = snd_le32(p);
    uint32_t hdr = ((h >> 4) & 15u) * 4u;
    if ((h & 15u) || hdr < 24u || hdr > bytes || (h >> 8) != bytes) {
        return -1;
    }
    if ((snd_le32(p + 4) & SND_GPR_DOMAIN_MASK) != (3u | (2u << 8)) ||
        snd_le32(p + 8) != 1 || snd_le32(p + 12) != 1 ||
        snd_le32(p + 16) != token) {
        return 1;
    }
    uint32_t opcode = snd_le32(p + 20);
    if (opcode == SND_SPF_STATE_RSP) {
        if (bytes - hdr != 4u) {
            return -1;
        }
        *state = snd_le32(p + hdr);
        return 0;
    }
    if (opcode == SND_BASIC_RSP) {
        if (bytes - hdr < 8u) {
            return -1;
        }
        if (snd_le32(p + hdr) == SND_GET_SPF_STATE &&
            snd_le32(p + hdr + 4)) {
            return -2;
        }
    }
    return 1;
}
