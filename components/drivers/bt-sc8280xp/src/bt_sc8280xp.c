/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * WCN6855 Bluetooth HCI controller on SC8280XP QUP0 SE2 (GENI UART2).
 *
 * Reference code was consulted only for SoC register offsets, QUP register
 * layout and QCA UART protocol byte formats.  The implementation below uses
 * an event-driven H4 receiver, a ring of completed events, a generic HCI
 * command transaction and table-driven firmware tagging.
 */

#include "bluetooth.h"
#include "bluetooth_ops.h"
#include "gpio.h"
#include "gpio_sc8280xp.h"
#include "libuser.h"
#include "runtime.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- hardware constants (register offsets only) ------------------------ */
#define BT_UART_PA 0x00988000ULL
#define BT_UART_SIZE 0x4000u
#define BT_GCC_PA 0x00100000ULL
#define BT_GCC_SIZE 0x100000u
#define BT_QUP_PA 0x009c0000ULL
#define BT_QUP_SIZE 0x4000u
#define BT_FUSE_PA 0x00784000ULL
#define BT_FUSE_SIZE 0x4000u
#define BT_UART2_ROOT 0x173a8u
#define BT_GPIO_EN 133u
#define BT_GPIO_CTS 121u
#define BT_GPIO_RTS 122u
#define BT_GPIO_TX 123u
#define BT_GPIO_RX 124u

#define BT_FW_DIR "/fat/etc/firmware/"
#define BT_FW_LIMIT (192u * 1024u)
#define BT_EVENT_RING 16u
#define BT_CMD_TIMEOUT_MS 5000u
#define BT_SOF 0x01
#define BT_EVT 0x04
#define BT_IBS_WAKE_REQ 0xfd
#define BT_IBS_SLEEP 0xfe
#define BT_IBS_WAKE_ACK 0xfc
#define BT_OP_ROM_VERSION 0xfc00u
#define BT_OP_DOWNLOAD 0xfc00u
#define BT_OP_LOGGING 0xfc17u
#define BT_OP_RESET 0x0c03u
#define BT_H4_MAX 258u

typedef struct {
    uintptr_t uart;
    uintptr_t gcc;
    uintptr_t qup;
    unsigned tx_fifo;
    unsigned rx_fifo;
    uint32_t rx_shift;
    unsigned rx_avail;
    int mapped;
    int transport_up;
} bt_hw_t;

typedef struct {
    uint8_t type;
    uint8_t hdr[4];
    uint8_t hdr_len;
    uint8_t hdr_pos;
    uint32_t payload_left;
    uint16_t len;
    uint8_t buf[BT_EVENT_MAX];
} bt_h4_rx_t;

typedef struct {
    uint8_t bytes[BT_EVENT_MAX];
    uint16_t len;
} bt_event_t;

typedef struct {
    bt_hw_t hw;
    bt_h4_rx_t h4;
    int awake;
    bt_event_t ring[BT_EVENT_RING];
    unsigned ring_head;
    unsigned ring_count;
    int transport_failed;
    int controller_up;
    bt_status_t status;
} bt_dev_t;

static bt_dev_t g_bt;

/* ---- primitives --------------------------------------------------------- */

static inline uint64_t bt_counter(void) {
    uint64_t value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline uint64_t bt_counter_hz(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static uint64_t bt_ms(void) {
    uint64_t hz = bt_counter_hz();
    return hz ? (bt_counter() * 1000ULL) / hz : (uint64_t)rt_monotonic_ms();
}

static void bt_delay_us(unsigned us) {
    if (us >= 1000u) {
        (void)rt_sleep_ticks((us + 999u) / 1000u);
        return;
    }
    uint64_t hz = bt_counter_hz();
    if (!hz) {
        return;
    }
    uint64_t ticks = (hz * (uint64_t)us) / 1000000ULL;
    uint64_t start = bt_counter();
    while (bt_counter() - start < (ticks ? ticks : 1u)) {
        __asm__ volatile("nop");
    }
}

static void bt_msg(const char *fmt, ...) {
    char text[224];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (n > 0) {
        (void)rt_console_write_async(
            text, (unsigned long)((unsigned)n < sizeof(text)
                                      ? (unsigned)n
                                      : sizeof(text) - 1u));
    }
}

static void bt_note_error(const char *text) {
    if (!text) {
        return;
    }
    strncpy(g_bt.status.last_error, text, sizeof(g_bt.status.last_error) - 1u);
    g_bt.status.last_error[sizeof(g_bt.status.last_error) - 1u] = 0;
}

static uint32_t reg_read(uintptr_t base, uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(base + off);
    __asm__ volatile("dmb sy" ::: "memory");
    return v;
}

static void reg_write(uintptr_t base, uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void reg_mask(uintptr_t base, uint32_t off, uint32_t clear,
                     uint32_t set) {
    reg_write(base, off, (reg_read(base, off) & ~clear) | set);
}

static int reg_poll_clear(uintptr_t base, uint32_t off, uint32_t mask,
                          unsigned timeout_ms) {
    uint64_t end = bt_ms() + timeout_ms;
    do {
        if (!(reg_read(base, off) & mask)) {
            return 0;
        }
        bt_delay_us(200);
    } while (bt_ms() < end);
    return -1;
}

static void *map_region(uintptr_t pa, uint32_t size) {
    long va = rt_map_device((unsigned long)pa, size);
    return va > 0 ? (void *)(uintptr_t)va : 0;
}

static int bt_hw_map(void) {
    if (g_bt.hw.mapped) {
        return 0;
    }
    g_bt.hw.uart = (uintptr_t)map_region(BT_UART_PA, BT_UART_SIZE);
    g_bt.hw.gcc = (uintptr_t)map_region(BT_GCC_PA, BT_GCC_SIZE);
    g_bt.hw.qup = (uintptr_t)map_region(BT_QUP_PA, BT_QUP_SIZE);
    if (!g_bt.hw.uart || !g_bt.hw.gcc || !g_bt.hw.qup) {
        bt_note_error("MMIO map failed");
        return -1;
    }
    g_bt.hw.mapped = 1;
    return 0;
}

static int bt_reset_impl(unsigned int enable) {
    if (bt_hw_map() != 0) {
        return -1;
    }
    gpio_output(0, BT_GPIO_EN, enable ? 1u : 0u);
    gpio_pull(0, BT_GPIO_EN, GPIO_PULL_NONE);
    gpio_config(0, BT_GPIO_EN, GPIO_FUNC_OUTPUT);
    gpio_sc8280xp_set_drive(BT_GPIO_EN, 7u);
    return 0;
}

/* ---- H4 byte stream receiver ------------------------------------------- */

static int h4_reset(bt_h4_rx_t *rx) {
    memset(rx, 0, sizeof(*rx));
    return 0;
}

static int h4_push(bt_h4_rx_t *rx, uint8_t byte) {
    if (!rx->type) {
        if (byte == BT_IBS_WAKE_REQ || byte == BT_IBS_SLEEP ||
            byte == BT_IBS_WAKE_ACK) {
            return byte; /* control token, not H4 framed */
        }
        if (byte < 2u || byte > 5u) {
            return 0;
        }
        rx->type = byte;
        rx->hdr_pos = 0;
        rx->hdr_len = byte == BT_EVT ? 2u : (byte == 3u ? 3u : 4u);
        rx->len = 0;
        rx->payload_left = 0;
        return 0;
    }
    if (rx->hdr_pos < rx->hdr_len) {
        rx->hdr[rx->hdr_pos++] = byte;
        if (rx->hdr_pos != rx->hdr_len) {
            return 0;
        }
        if (rx->type == BT_EVT) {
            rx->payload_left = rx->hdr[1];
        } else if (rx->type == 3u) {
            rx->payload_left = rx->hdr[2];
        } else {
            rx->payload_left = (uint32_t)rx->hdr[2] |
                               ((uint32_t)rx->hdr[3] << 8);
        }
        if (rx->type == 5u) {
            rx->payload_left &= 0x3fffu;
        }
        if (rx->type == BT_EVT) {
            rx->buf[0] = rx->hdr[0];
            rx->buf[1] = rx->hdr[1];
            rx->len = 2;
        }
        if (!rx->payload_left) {
            goto complete;
        }
        return 0;
    }
    if (rx->type == BT_EVT && rx->len < BT_EVENT_MAX) {
        rx->buf[rx->len++] = byte;
    }
    rx->payload_left--;
complete:
    if (rx->payload_left) {
        return 0;
    }
    if (rx->type == BT_EVT) {
        rx->type = 0;
        return 1;
    }
    rx->type = 0;
    return 0;
}

/* ---- GENI UART2 access -------------------------------------------------- */

static int uart_read_byte(uint8_t *out) {
    uint32_t irq = reg_read(g_bt.hw.uart, 0x640);
    if (irq & ((3u << 24) | (3u << 9) | (3u << 11))) {
        bt_note_error("UART RX error");
        return -1;
    }
    if (irq) {
        reg_write(g_bt.hw.uart, 0x648, irq);
    }
    if (!g_bt.hw.rx_avail) {
        uint32_t fifo = reg_read(g_bt.hw.uart, 0x804);
        unsigned words = fifo & 0x1ffffffu;
        if (!words) {
            return 0;
        }
        if (words > g_bt.hw.rx_fifo) {
            bt_note_error("UART RX FIFO invalid");
            return -1;
        }
        unsigned bytes = 4;
        if (words == 1u && (fifo & (1u << 31))) {
            bytes = (fifo >> 28) & 7u;
            if (!bytes) {
                bytes = 4;
            }
        }
        if (bytes > 4) {
            bt_note_error("UART RX tail invalid");
            return -1;
        }
        g_bt.hw.rx_shift = reg_read(g_bt.hw.uart, 0x780);
        g_bt.hw.rx_avail = bytes;
    }
    *out = (uint8_t)g_bt.hw.rx_shift;
    g_bt.hw.rx_shift >>= 8;
    g_bt.hw.rx_avail--;
    return 1;
}

static int uart_send(const uint8_t *data, unsigned len) {
    if (!data || !len || len > 259u) {
        return -1;
    }
    reg_write(g_bt.hw.uart, 0x618, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0x270, len);
    reg_write(g_bt.hw.uart, 0x600, 1u << 27);
    unsigned sent = 0;
    uint64_t end = bt_ms() + 1000u;
    do {
        uint32_t irq = reg_read(g_bt.hw.uart, 0x610);
        if (irq & ((7u << 1) | (3u << 28))) {
            break;
        }
        unsigned free_words = reg_read(g_bt.hw.uart, 0x800) & 0xfffffffu;
        while (free_words < g_bt.hw.tx_fifo - 1u && sent < len) {
            uint32_t word = 0;
            for (unsigned i = 0; i < 4u && sent < len; i++) {
                word |= (uint32_t)data[sent++] << (i * 8u);
            }
            reg_write(g_bt.hw.uart, 0x700, word);
            free_words++;
        }
        if (irq & 1u) {
            reg_write(g_bt.hw.uart, 0x618, irq);
            return sent == len ? 0 : -1;
        }
        if (irq & (1u << 30)) {
            reg_write(g_bt.hw.uart, 0x618, 1u << 30);
        }
        bt_delay_us(100);
    } while (bt_ms() < end);
    reg_write(g_bt.hw.uart, 0x604, 2);
    (void)reg_poll_clear(g_bt.hw.uart, 0x40, 1, 100);
    bt_note_error("UART TX timeout");
    return -1;
}

static int bt_rx_pump(void) {
    uint8_t byte;
    for (unsigned budget = 0; budget < 4096u; budget++) {
        int rc = uart_read_byte(&byte);
        if (rc < 0) {
            return -1;
        }
        if (!rc) {
            break;
        }
        int token = h4_push(&g_bt.h4, byte);
        if (token == BT_IBS_WAKE_REQ) {
            uint8_t ack = BT_IBS_WAKE_ACK;
            if (uart_send(&ack, 1) != 0) {
                return -1;
            }
        } else if (token == BT_IBS_SLEEP) {
            g_bt.awake = 0;
        } else if (token == BT_IBS_WAKE_ACK) {
            g_bt.awake = 1;
        } else if (token == 1) {
            if (g_bt.ring_count == BT_EVENT_RING) {
                bt_note_error("HCI event ring overflow");
                return -1;
            }
            unsigned slot =
                (g_bt.ring_head + g_bt.ring_count) % BT_EVENT_RING;
            g_bt.ring[slot].len = g_bt.h4.len;
            memcpy(g_bt.ring[slot].bytes, g_bt.h4.buf, g_bt.h4.len);
            g_bt.ring_count++;
            g_bt.status.events++;
        }
    }
    return 0;
}

static int bt_event_pop(uint8_t *out, unsigned cap) {
    if (bt_rx_pump() != 0) {
        return -1;
    }
    if (!g_bt.ring_count) {
        return 0;
    }
    bt_event_t *ev = &g_bt.ring[g_bt.ring_head];
    if (!out || ev->len > cap) {
        return -1;
    }
    memcpy(out, ev->bytes, ev->len);
    int len = ev->len;
    g_bt.ring_head = (g_bt.ring_head + 1u) % BT_EVENT_RING;
    g_bt.ring_count--;
    return len;
}

static int hci_transmit(const uint8_t *cmd, unsigned len) {
    uint8_t frame[BT_H4_MAX + 1u];
    if (!cmd || len < 3u || len > BT_H4_MAX || len != cmd[2] + 3u) {
        return -1;
    }
    if (bt_rx_pump() != 0) {
        return -1;
    }
    if (!g_bt.awake) {
        uint64_t end = bt_ms() + 2000u;
        uint64_t next = 0;
        while (!g_bt.awake && bt_ms() < end) {
            if (bt_ms() >= next) {
                uint8_t wake = BT_IBS_WAKE_REQ;
                if (uart_send(&wake, 1) != 0) {
                    return -1;
                }
                next = bt_ms() + 100u;
            }
            if (bt_rx_pump() != 0) {
                return -1;
            }
            bt_delay_us(1000);
        }
        if (!g_bt.awake) {
            bt_note_error("controller did not wake");
            return -1;
        }
    }
    frame[0] = BT_SOF;
    memcpy(frame + 1, cmd, len);
    return uart_send(frame, len + 1u);
}

static int hci_xact(unsigned short opcode, const uint8_t *params,
                    unsigned len, uint8_t *event, unsigned cap) {
    uint8_t cmd[BT_H4_MAX];
    uint8_t ev[BT_EVENT_MAX];
    if (len > 255u) {
        return -1;
    }
    cmd[0] = (uint8_t)opcode;
    cmd[1] = (uint8_t)(opcode >> 8);
    cmd[2] = (uint8_t)len;
    if (len && params) {
        memcpy(cmd + 3, params, len);
    }
    if (hci_transmit(cmd, len + 3u) != 0) {
        return -1;
    }
    uint64_t end = bt_ms() + BT_CMD_TIMEOUT_MS;
    while (bt_ms() < end) {
        int got = bt_event_pop(ev, sizeof(ev));
        if (got < 0) {
            return -1;
        }
        if (!got) {
            bt_delay_us(1000);
            continue;
        }
        if (got >= 6 && ev[0] == 0x0e && ev[3] == (uint8_t)opcode &&
            ev[4] == (uint8_t)(opcode >> 8)) {
            if (ev[5] != 0) {
                return -1;
            }
            g_bt.status.commands++;
            if (!event || cap < (unsigned)got) {
                return 0;
            }
            memcpy(event, ev, (size_t)got);
            return got;
        }
        if (got >= 6 && ev[0] == 0x0f && ev[2] &&
            ev[4] == (uint8_t)opcode && ev[5] == (uint8_t)(opcode >> 8)) {
            return -1;
        }
    }
    bt_note_error("HCI command timeout");
    return -1;
}

/* ---- firmware parsing and download ------------------------------------- */

typedef struct {
    uint32_t product;
    uint32_t soc;
    uint16_t patch;
    uint16_t rom;
} qca_version_t;

static uint16_t get16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get24(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static uint32_t get32(const uint8_t *p) {
    return get24(p) | ((uint32_t)p[3] << 24);
}

static int qca_decode_version(const uint8_t *ev, unsigned len,
                              qca_version_t *v) {
    if (!ev || !v || len != 20u || ev[0] != 0x0e || ev[1] != 18u ||
        ev[3] != 0x00 || ev[4] != 0xfc || ev[5] != 0x00 || ev[6] != 0x19) {
        return -1;
    }
    v->product = get32(ev + 8);
    v->patch = get16(ev + 12);
    v->rom = get16(ev + 14);
    v->soc = get32(ev + 16);
    return (v->soc && v->rom) ? 0 : -1;
}

static int qca_file_names(const qca_version_t *v, unsigned board,
                          char patch[32], char nvm[32]) {
    unsigned rom = ((v->rom & 0x0f00u) >> 4) | (v->rom & 0x0fu);
    if (v->product != 0x13u || rom != 0x21u) {
        return -1;
    }
    memset(patch, 0, 32);
    memset(nvm, 0, 32);
    strcpy(patch, "wcnhpbtfw21.tlv");
    strcpy(nvm, "wcnhpnv21");
    unsigned n = 9;
    if ((v->soc & 0xff00u) == 0x1200u) {
        nvm[n++] = 'g';
    }
    if (!board || board == 0xffffu) {
        memcpy(nvm + n, ".bin", 4);
        return 0;
    }
    nvm[n++] = '.';
    nvm[n++] = 'b';
    static const char hex[] = "0123456789abcdef";
    if (board > 0xfffu) {
        nvm[n++] = hex[(board >> 12) & 15u];
    }
    if (board > 0xffu) {
        nvm[n++] = hex[(board >> 8) & 15u];
    }
    nvm[n++] = hex[(board >> 4) & 15u];
    nvm[n++] = hex[board & 15u];
    nvm[n] = 0;
    return 0;
}

static int qca_patch_info(const uint8_t *data, unsigned size,
                          const qca_version_t *v, unsigned *mode) {
    if (!data || !v || !mode || size < 28u || data[0] != 1u ||
        get24(data + 1) != size - 4u) {
        return -1;
    }
    if (get16(data + 16) != (uint16_t)v->product ||
        get16(data + 18) != v->rom || data[14] > 3u) {
        return -1;
    }
    *mode = data[14];
    return 0;
}

static int addr_is_default(const uint8_t a[6]) {
    static const uint8_t dflt[6] = {0xad, 0x5a, 0, 0, 0, 0};
    int any = 0, none = 0;
    for (unsigned i = 0; i < 6u; i++) {
        any |= a[i];
        none |= (uint8_t)~a[i];
    }
    return !any || !none || !memcmp(a, dflt, 6);
}

typedef struct {
    unsigned tag;
    unsigned len;
    uint8_t *data;
} nvm_tag_t;

static int nvm_next_tag(const uint8_t *buf, unsigned pos, unsigned end,
                        nvm_tag_t *out) {
    if (end - pos < 12u) {
        return -1;
    }
    unsigned tag = get16(buf + pos);
    unsigned len = get16(buf + pos + 2);
    if (len > end - pos - 12u) {
        return -1;
    }
    out->tag = tag;
    out->len = len;
    out->data = (uint8_t *)(buf + pos + 12);
    return (int)len;
}

static int qca_prepare_nvm(uint8_t *buf, unsigned size, const uint8_t *addr) {
    if (!buf || size < 8u || get24(buf + 1) != size - 4u) {
        return -1;
    }
    unsigned pos_off = 4;
    if (buf[0] == 4u) {
        if (buf[4] != 2u || get24(buf + 5) > size - 8u) {
            return -1;
        }
        pos_off = 8;
    } else if (buf[0] != 2u) {
        return -1;
    }
    /* The length field is the 3 bytes immediately following the type byte:
     * for type 2 at offset 1, for the nested type 2 header at offset 5. */
    unsigned end = pos_off + get24(buf + pos_off - 3);
    if (end > size) {
        return -1;
    }
    int has_log = 0, has_addr = 0;
    for (unsigned p = pos_off; p < end;) {
        nvm_tag_t t;
        int len = nvm_next_tag(buf, p, end, &t);
        if (len < 0 || (t.tag == 17u && t.len < 3u) ||
            (t.tag == 27u && !t.len) || (t.tag == 2u && t.len != 6u)) {
            return -1;
        }
        if (t.tag == 17u) {
            has_log = 1;
        } else if (t.tag == 2u) {
            has_addr = 1;
            if (addr_is_default(t.data) &&
                (!addr || addr_is_default(addr))) {
                return -1;
            }
        }
        p += 12u + (unsigned)len;
    }
    if (!has_log || !has_addr) {
        return -1;
    }
    for (unsigned p = pos_off; p < end;) {
        nvm_tag_t t;
        int len = nvm_next_tag(buf, p, end, &t);
        if (len < 0) {
            return -1;
        }
        if (t.tag == 17u) {
            t.data[0] &= (uint8_t)~0x80u;
            t.data[1] = 0;
        } else if (t.tag == 27u) {
            t.data[0] &= (uint8_t)~1u;
        } else if (t.tag == 2u && addr_is_default(t.data) && addr) {
            memcpy(t.data, addr, 6);
        }
        p += 12u + (unsigned)len;
    }
    return 0;
}

static uint8_t g_fw_image[BT_FW_LIMIT];

static int load_fw_blob(const char *name, unsigned *size_out) {
    char path[96];
    snprintf(path, sizeof(path), BT_FW_DIR "%s", name);
    long fd = oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        bt_msg("[bt] missing firmware %s\n", path);
        return -1;
    }
    oa_stat_t st;
    if (oa_fstat((int)fd, &st) != 0 || st.size < 4 ||
        st.size > sizeof(g_fw_image)) {
        (void)oa_close((int)fd);
        return -1;
    }
    unsigned size = (unsigned)st.size;
    unsigned done = 0;
    while (done < size) {
        long n = oa_read((int)fd, g_fw_image + done, size - done);
        if (n <= 0) {
            (void)oa_close((int)fd);
            return -1;
        }
        done += (unsigned)n;
    }
    (void)oa_close((int)fd);
    *size_out = size;
    bt_msg("[bt] loaded %s (%u bytes)\n", name, size);
    return 0;
}

static int qca_download(const uint8_t *data, unsigned size, unsigned mode) {
    uint8_t packet[248];
    uint8_t ev[BT_EVENT_MAX];
    for (unsigned pos = 0; pos < size;) {
        unsigned chunk = size - pos;
        if (chunk > 243u) {
            chunk = 243u;
        }
        packet[0] = 0x00;
        packet[1] = 0xfc;
        packet[2] = (uint8_t)(chunk + 2u);
        packet[3] = 0x1e;
        packet[4] = (uint8_t)chunk;
        memcpy(packet + 5, data + pos, chunk);
        int final = (pos + chunk == size);
        if ((mode == 1u || mode == 3u) && !final) {
            if (hci_transmit(packet, chunk + 5u) != 0) {
                return -1;
            }
        } else {
            int got = hci_xact(BT_OP_DOWNLOAD, packet + 3, chunk + 2u, ev,
                               sizeof(ev));
            if (got != 7 || ev[6] != 0x1e) {
                bt_msg("[bt] dl fail pos=%u chunk=%u got=%d ev=%x %x %x %x "
                       "%x %x %x\n",
                       pos, chunk, got, got > 0 ? ev[0] : 0,
                       got > 1 ? ev[1] : 0, got > 2 ? ev[2] : 0,
                       got > 3 ? ev[3] : 0, got > 4 ? ev[4] : 0,
                       got > 5 ? ev[5] : 0, got > 6 ? ev[6] : 0);
                return -1;
            }
        }
        pos += chunk;
    }
    return 0;
}

/* ---- modem clock / SE / pin initialization ----------------------------- */

static uint64_t parent_rate(unsigned cfg, unsigned m, unsigned nreg) {
    unsigned sel = (cfg >> 8) & 7u;
    uint64_t base = sel == 0 ? 19200000ULL
                    : sel == 1 ? 600000000ULL
                    : sel == 6 ? 300000000ULL
                               : 0ULL;
    uint64_t rate = base * 2ULL / ((cfg & 31u) + 1u);
    if (cfg & 0x3000u) {
        unsigned n = ((~nreg) & 0xffffu) + m;
        rate = n ? rate * m / n : 0ULL;
    }
    return rate;
}

static int uart_clock_config(void) {
    unsigned sampling = reg_read(g_bt.hw.qup, 4) >= 0x20050000u ? 16u : 32u;
    uint64_t target = 115200ULL * sampling;
    uint64_t rate = 0;
    unsigned idx = 0;
    if (reg_read(g_bt.hw.gcc, BT_UART2_ROOT + 0x14) & 1u) {
        for (idx = 0; idx < 8u; idx++) {
            rate = parent_rate(
                reg_read(g_bt.hw.gcc, BT_UART2_ROOT + 0x1c + idx * 4u),
                reg_read(g_bt.hw.gcc, BT_UART2_ROOT + 0x5c + idx * 4u) &
                    0xffffu,
                reg_read(g_bt.hw.gcc, BT_UART2_ROOT + 0x9c + idx * 4u));
            if (rate >= target && rate % target == 0 &&
                rate / target <= 4095u) {
                break;
            }
        }
        if (idx == 8u) {
            bt_note_error("no exact 115200 root");
            return -1;
        }
    } else {
        reg_write(g_bt.hw.gcc, 0x52028,
                  reg_read(g_bt.hw.gcc, 0x52028) | 1u);
        reg_write(g_bt.hw.gcc, BT_UART2_ROOT + 8, 384u);
        reg_write(g_bt.hw.gcc, BT_UART2_ROOT + 12,
                  (~(15625u - 384u)) & 0xffffu);
        reg_write(g_bt.hw.gcc, BT_UART2_ROOT + 16, (~15625u) & 0xffffu);
        uint32_t cfg = reg_read(g_bt.hw.gcc, BT_UART2_ROOT + 4);
        reg_write(g_bt.hw.gcc, BT_UART2_ROOT + 4,
                  (cfg & ~0x373fu) | 0x2601u);
        reg_mask(g_bt.hw.gcc, BT_UART2_ROOT, 0, 1u);
        if (reg_poll_clear(g_bt.hw.gcc, BT_UART2_ROOT, 1u, 100) != 0) {
            bt_note_error("UART root start timeout");
            return -1;
        }
        rate = 7372800ULL;
    }
    uint32_t divider = 1u | ((uint32_t)(rate / target) << 4);
    reg_write(g_bt.hw.uart, 0x7c, idx);
    reg_write(g_bt.hw.uart, 0x48, divider);
    reg_write(g_bt.hw.uart, 0x4c, divider);
    return 0;
}

static int uart_open_transport(void) {
    if (bt_hw_map() != 0) {
        return -1;
    }
    g_bt.hw.transport_up = 0;
    reg_mask(g_bt.hw.gcc, 0x52008, 0, 0x13c0u);
    static const uint32_t gates[] = {0x17004u, 0x17008u, 0x1700cu, 0x17014u,
                                     0x173a4u};
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); i++) {
        if (reg_poll_clear(g_bt.hw.gcc, gates[i], 1u << 31, 100) != 0) {
            bt_note_error("UART gate off");
            return -1;
        }
    }
    if (((reg_read(g_bt.hw.uart, 0x68) >> 8) & 0xffu) != 2u) {
        bt_note_error("SE2 is not a UART");
        return -1;
    }
    (void)bt_reset_impl(0);
    for (unsigned pin = BT_GPIO_CTS; pin <= BT_GPIO_RX; pin++) {
        unsigned pull = pin == BT_GPIO_CTS ? 2u
                        : pin == BT_GPIO_RX ? 3u
                                            : 0u;
        gpio_sc8280xp_config_mux(pin, 1u, pull, 0u, 0);
    }
    if (reg_read(g_bt.hw.uart, 0x40) & 1u) {
        reg_write(g_bt.hw.uart, 0x604, 2);
    }
    if (reg_read(g_bt.hw.uart, 0x40) & 0x1000u) {
        reg_write(g_bt.hw.uart, 0x634, 2);
    }
    if (reg_poll_clear(g_bt.hw.uart, 0x40, 0x1001u, 100) != 0) {
        bt_note_error("UART sequencer abort timeout");
        return -1;
    }
    g_bt.hw.tx_fifo = (reg_read(g_bt.hw.uart, 0xe24) >> 16) & 0x3fu;
    g_bt.hw.rx_fifo = (reg_read(g_bt.hw.uart, 0xe28) >> 16) & 0x3fu;
    if (g_bt.hw.tx_fifo < 4u || g_bt.hw.rx_fifo < 4u) {
        bt_note_error("UART FIFO depth invalid");
        return -1;
    }
    reg_mask(g_bt.hw.uart, 0x28, 0, 0x7fu);
    reg_mask(g_bt.hw.uart, 0xe30, 0, 15u);
    reg_write(g_bt.hw.uart, 0x24, 0x7fu);
    reg_write(g_bt.hw.uart, 0x20, 1);
    reg_write(g_bt.hw.uart, 0xe18, 0);
    reg_write(g_bt.hw.uart, 0xe1c, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0x258, 0);
    reg_write(g_bt.hw.uart, 0x254, 0);
    reg_write(g_bt.hw.uart, 0x614, 0x33c0007fu);
    reg_write(g_bt.hw.uart, 0x644, 0x03003e3fu);
    reg_write(g_bt.hw.uart, 0x618, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0x648, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0xc44, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0xd44, 0xffffffffu);
    reg_write(g_bt.hw.uart, 0x260, 0x4380eu);
    reg_write(g_bt.hw.uart, 0x264, 0xc3e0eu);
    reg_write(g_bt.hw.uart, 0x284, 0x4380eu);
    reg_write(g_bt.hw.uart, 0x288, 0xc3e0eu);
    reg_write(g_bt.hw.uart, 0x25c, 0);
    reg_write(g_bt.hw.uart, 0x280, 0);
    reg_write(g_bt.hw.uart, 0x2a4, 0);
    reg_write(g_bt.hw.uart, 0x2a8, 0);
    reg_write(g_bt.hw.uart, 0x268, 8);
    reg_write(g_bt.hw.uart, 0x28c, 8);
    reg_write(g_bt.hw.uart, 0x26c, 0);
    reg_write(g_bt.hw.uart, 0x22c, 0);
    reg_write(g_bt.hw.uart, 0x294, 160);
    reg_write(g_bt.hw.uart, 0x2ac, 0);
    reg_write(g_bt.hw.uart, 0x80c, 2);
    reg_write(g_bt.hw.uart, 0x810, 1);
    reg_write(g_bt.hw.uart, 0x814, g_bt.hw.rx_fifo - 2u);
    if (uart_clock_config() != 0) {
        return -1;
    }
    for (unsigned i = 0;
         i < g_bt.hw.rx_fifo && (reg_read(g_bt.hw.uart, 0x804) & 0x1ffffffu);
         i++) {
        (void)reg_read(g_bt.hw.uart, 0x780);
    }
    g_bt.hw.rx_avail = 0;
    reg_write(g_bt.hw.uart, 0x630, 1u << 27);
    bt_delay_us(100000);
    (void)bt_reset_impl(1);
    bt_delay_us(150000);
    g_bt.hw.transport_up = 1;
    return 0;
}

/* ---- controller bring-up ----------------------------------------------- */

static int read_fuse_address(uint8_t out[6]) {
    void *va = map_region(BT_FUSE_PA, BT_FUSE_SIZE);
    if (!va) {
        return -1;
    }
    uintptr_t base = (uintptr_t)va;
    uint32_t serial = reg_read(base, 0x2134);
    uint32_t oem = reg_read(base, 0x2138);
    if (!serial || serial == 0xffffffffu) {
        return -1;
    }
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned i = 0; i < 8u; i++) {
        uint32_t word = i < 4u ? serial : oem;
        hash ^= (word >> ((i & 3u) * 8u)) & 0xffu;
        hash *= 1099511628211ULL;
    }
    for (unsigned i = 0; i < 5u; i++) {
        out[i] = (uint8_t)(hash >> (8u * i));
    }
    out[5] = 2;
    return 0;
}

static int controller_setup(void) {
    if (uart_open_transport() != 0) {
        return -1;
    }
    h4_reset(&g_bt.h4);
    g_bt.ring_head = 0;
    g_bt.ring_count = 0;
    g_bt.awake = 1;
    g_bt.status.events = 0;
    g_bt.status.commands = 0;

    uint8_t ev[BT_EVENT_MAX];
    uint8_t sub = 0x19;
    int n = hci_xact(BT_OP_ROM_VERSION, &sub, 1, ev, sizeof(ev));
    qca_version_t ver;
    if (n < 0 || qca_decode_version(ev, (unsigned)n, &ver) != 0) {
        bt_note_error("ROM version query failed");
        return -1;
    }
    g_bt.status.product = ver.product;
    g_bt.status.soc = ver.soc;
    g_bt.status.rom = ver.rom;
    g_bt.status.patch = ver.patch;
    char patch_name[32], nvm_name[32];
    if (qca_file_names(&ver, 0, patch_name, nvm_name) != 0) {
        bt_note_error("unknown ROM/product");
        return -1;
    }
    strncpy(g_bt.status.firmware, patch_name,
            sizeof(g_bt.status.firmware) - 1u);
    unsigned size = 0, mode = 0;
    if (load_fw_blob(patch_name, &size) != 0 ||
        qca_patch_info(g_fw_image, size, &ver, &mode) != 0 ||
        qca_download(g_fw_image, size, mode) != 0) {
        bt_note_error("patch download failed");
        return -1;
    }
    bt_delay_us(10000);

    sub = 0x23;
    n = hci_xact(BT_OP_ROM_VERSION, &sub, 1, ev, sizeof(ev));
    if (n < 10 || ev[6] != sub) {
        bt_note_error("board id query failed");
        return -1;
    }
    unsigned board = ((unsigned)ev[8] << 8) | ev[9];
    g_bt.status.board = board;
    if (qca_file_names(&ver, board, patch_name, nvm_name) != 0) {
        bt_note_error("NVM name unavailable");
        return -1;
    }
    if (load_fw_blob(nvm_name, &size) != 0) {
        if (!board || board == 0xffffu ||
            qca_file_names(&ver, 0, patch_name, nvm_name) != 0 ||
            load_fw_blob(nvm_name, &size) != 0) {
            bt_note_error("NVM file missing");
            return -1;
        }
    }
    strncpy(g_bt.status.nvm, nvm_name, sizeof(g_bt.status.nvm) - 1u);
    if (read_fuse_address(g_bt.status.address) != 0) {
        uint64_t seed = bt_ms() ^ 0x9e3779b97f4a7c15ULL;
        for (unsigned i = 0; i < 5u; i++) {
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            g_bt.status.address[i] = (uint8_t)(seed >> 32);
        }
        g_bt.status.address[5] = 2;
    }
    int nvm_prep = qca_prepare_nvm(g_fw_image, size, g_bt.status.address);
    if (nvm_prep != 0) {
        bt_msg("[bt] nvm prepare failed rc=%d size=%u\n", nvm_prep, size);
        bt_note_error("NVM prepare failed");
        return -1;
    }
    if (qca_download(g_fw_image, size, 0) != 0) {
        bt_note_error("NVM download failed");
        return -1;
    }
    uint8_t no_log[2] = {0x14, 0x00};
    if (hci_xact(BT_OP_LOGGING, no_log, sizeof(no_log), ev, sizeof(ev)) < 0 ||
        hci_xact(BT_OP_RESET, 0, 0, ev, sizeof(ev)) < 0) {
        bt_note_error("HCI reset failed");
        return -1;
    }
    bt_msg("[bt] ready addr=%02x:%02x:%02x:%02x:%02x:%02x\n",
           g_bt.status.address[5], g_bt.status.address[4],
           g_bt.status.address[3], g_bt.status.address[2],
           g_bt.status.address[1], g_bt.status.address[0]);
    return 0;
}

static int bt_init_impl(void) {
    if (g_bt.controller_up) {
        return 0;
    }
    memset(&g_bt.status, 0, sizeof(g_bt.status));
    g_bt.controller_up = 0;
    if (controller_setup() != 0) {
        bt_msg("[bt] setup failed: %s\n", g_bt.status.last_error);
        (void)bt_reset_impl(0);
        return -1;
    }
    g_bt.controller_up = 1;
    g_bt.status.ready = 1;
    return 0;
}

static int bt_get_status_impl(bt_status_t *out) {
    if (!out) {
        return -22;
    }
    *out = g_bt.status;
    out->ready = g_bt.controller_up ? 1u : 0u;
    return 0;
}

static int bt_command_impl(unsigned short opcode, const unsigned char *params,
                           unsigned int length, unsigned char *event,
                           unsigned int cap) {
    if (!g_bt.controller_up) {
        return -19;
    }
    return hci_xact(opcode, params, length, event, cap);
}

static int bt_read_event_impl(unsigned char *event, unsigned int cap) {
    if (!g_bt.controller_up) {
        return -19;
    }
    return bt_event_pop(event, cap);
}

const oa_bluetooth_ops_t bt_sc8280xp_ops = {
    .init = bt_init_impl,
    .get_status = bt_get_status_impl,
    .command = bt_command_impl,
    .read_event = bt_read_event_impl,
    .reset = bt_reset_impl,
};

#ifndef OA_BLUETOOTH_OPS_ONLY
int bt_init(void) { return bt_init_impl(); }
int bt_get_status(bt_status_t *out) { return bt_get_status_impl(out); }
int bt_command(unsigned short opcode, const unsigned char *params,
               unsigned int length, unsigned char *event, unsigned int cap) {
    return bt_command_impl(opcode, params, length, event, cap);
}
int bt_read_event(unsigned char *event, unsigned int cap) {
    return bt_read_event_impl(event, cap);
}
int bt_reset(unsigned int enable) { return bt_reset_impl(enable); }
#endif /* OA_BLUETOOTH_OPS_ONLY */
