/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP ADSP boot (PAS 1), SMEM/SMP2P mailbox, RPMh votes and GLINK
 * transport.  All hardware accesses are performed from EL0 through the
 * generic runtime resource mapping / DMA interfaces.
 */

#include "snd_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- time and logging --------------------------------------------------- */

static inline uint64_t counter_value(void) {
    uint64_t value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline uint64_t counter_freq(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

uint64_t snd_now_ms(void) {
    uint64_t freq = counter_freq();
    if (freq) {
        return (counter_value() * 1000ULL) / freq;
    }
    long ms = rt_monotonic_ms();
    return ms > 0 ? (uint64_t)ms : 0;
}

static uint64_t now_ns(void) {
    uint64_t freq = counter_freq();
    if (freq) {
        return (counter_value() * 1000000000ULL) / freq;
    }
    return snd_now_ms() * 1000000ULL;
}

void snd_delay_us(uint32_t us) {
    if (!us) {
        return;
    }
    if (us >= 1000u) {
        (void)rt_sleep_ticks((unsigned long)((us + 999u) / 1000u));
        return;
    }
    uint64_t freq = counter_freq();
    if (freq) {
        uint64_t ticks = (freq * (uint64_t)us) / 1000000ULL;
        if (!ticks) {
            ticks = 1;
        }
        uint64_t start = counter_value();
        while (counter_value() - start < ticks) {
            __asm__ volatile("nop");
        }
        return;
    }
    for (volatile uint32_t i = 0; i < us * 20u; i++) {
    }
}

void snd_delay_ms(uint32_t ms) {
    if (ms) {
        snd_delay_us(ms * 1000u);
    }
}

static void log_append(const char *text, unsigned bytes) {
    if (text && bytes) {
        (void)rt_console_write_async(text, bytes);
    }
}

void snd_log(const char *format, ...) {
    char line[256];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if ((unsigned)n >= sizeof(line)) {
        n = (int)sizeof(line) - 1;
    }
    log_append(line, (unsigned)n);
}

int snd_checkpoint(const char *stage) {
    (void)stage;
    return 0;
}

/* ---- firmware ELF parsing / staging ------------------------------------ */

static int fw_loadable(const uint8_t *p) {
    return snd_le32(p) == 1u && snd_le32(p + 20) != 0u &&
           (snd_le32(p + 24) & 0x07000000u) != 0x02000000u;
}

static int fw_parse_hdr(const uint8_t *hdr, uint32_t hdr_len, uint32_t total,
                        snd_fw_info_t *out) {
    uint16_t machine = hdr ? snd_le16(hdr + 18) : 0;
    /* ADSP firmware uses the Qualcomm DSP6 ELF machine type; accept standard
     * 32-bit ARM images as well. */
    int machine_ok = machine == 40u || machine == 0xa4u;
    if (!hdr || !out || total < 52u || total > 16u * 1024u * 1024u ||
        hdr_len < 52u || memcmp(hdr, "\177ELF\1\1\1", 7) || !machine_ok ||
        snd_le16(hdr + 40) != 52u || snd_le16(hdr + 42) != 32u) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    uint32_t phoff = snd_le32(hdr + 28);
    uint32_t count = snd_le16(hdr + 44);
    if (!count || count > 32u || phoff < 52u || phoff > total ||
        count * 32u > total - phoff || phoff + count * 32u > hdr_len) {
        return -1;
    }
    uint64_t min = 0xffffffffULL;
    uint64_t max = 0;
    unsigned hashes = 0;
    unsigned loads = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = hdr + phoff + i * 32u;
        uint32_t off = snd_le32(p + 4);
        uint32_t pa = snd_le32(p + 12);
        uint32_t filesz = snd_le32(p + 16);
        uint32_t memsz = snd_le32(p + 20);
        uint32_t flags = snd_le32(p + 24);
        if ((flags & 0x07000000u) == 0x02000000u) {
            if (++hashes != 1u || off > total || filesz > total - off ||
                !filesz) {
                return -1;
            }
            out->hash_offset = off;
            out->hash_bytes = filesz;
        }
        if (!fw_loadable(p)) {
            continue;
        }
        if (!(flags & 0x08000000u) || filesz > memsz ||
            (filesz && (off > total || filesz > total - off)) ||
            (uint64_t)pa + memsz > 0x100000000ULL) {
            return -1;
        }
        if (pa < min) {
            min = pa;
        }
        if ((uint64_t)pa + memsz > max) {
            max = (uint64_t)pa + memsz;
        }
        for (uint32_t j = 0; j < i; j++) {
            const uint8_t *q = hdr + phoff + j * 32u;
            if (!fw_loadable(q)) {
                continue;
            }
            uint64_t start = snd_le32(q + 12);
            uint64_t end = start + snd_le32(q + 20);
            if ((uint64_t)pa < end && start < (uint64_t)pa + memsz) {
                return -1;
            }
        }
        loads++;
    }
    if (!hashes || !loads || (min & 4095u) || max <= min ||
        ((max + 4095u) & ~4095ULL) - min > SND_CARVEOUT_BYTES) {
        return -1;
    }
    uint32_t header_bytes = phoff + count * 32u;
    if (header_bytes > SND_METADATA_BYTES ||
        out->hash_bytes > SND_METADATA_BYTES - header_bytes) {
        return -1;
    }
    out->min_address = (uint32_t)min;
    out->span = (uint32_t)(((max + 4095u) & ~4095ULL) - min);
    out->header_bytes = header_bytes;
    out->phoff = phoff;
    out->phnum = count;
    return 0;
}

static int file_read_full(int fd, uint32_t off, void *dst, uint32_t len) {
    if (oa_lseek(fd, (long)off, 0) != (long)off) {
        return -1;
    }
    uint8_t *out = (uint8_t *)dst;
    uint32_t done = 0;
    while (done < len) {
        long n = oa_read(fd, out + done, len - done);
        if (n <= 0) {
            return -1;
        }
        done += (uint32_t)n;
    }
    return 0;
}

int snd_fw_stage_file(const char *path, volatile uint8_t *carveout,
                      snd_fw_info_t *info) {
    static uint8_t hdr[4096];
    static uint8_t chunk[65536];
    if (!path || !carveout || !info) {
        return -1;
    }
    long fd = oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        snd_log("[snd] firmware open failed %s rc=%ld\n", path, fd);
        return -1;
    }
    oa_stat_t st;
    if (oa_fstat((int)fd, &st) != 0 || st.size < 52 ||
        st.size > 16u * 1024u * 1024u) {
        snd_log("[snd] firmware stat failed %s size=%lu\n", path,
                (unsigned long)st.size);
        (void)oa_close((int)fd);
        return -1;
    }
    uint32_t total = (uint32_t)st.size;
    uint32_t hdr_len = total < sizeof(hdr) ? total : (uint32_t)sizeof(hdr);
    if (file_read_full((int)fd, 0, hdr, hdr_len) != 0 ||
        fw_parse_hdr(hdr, hdr_len, total, info) != 0) {
        snd_log("[snd] firmware ELF header invalid bytes=%u\n", total);
        (void)oa_close((int)fd);
        return -1;
    }
    for (uint32_t i = 0; i < info->phnum; i++) {
        const uint8_t *p = hdr + info->phoff + i * 32u;
        if (snd_le32(p) != 1u || snd_le32(p + 20) == 0u ||
            (snd_le32(p + 24) & 0x07000000u) == 0x02000000u) {
            continue;
        }
        uint32_t off = snd_le32(p + 4);
        uint32_t pa = snd_le32(p + 12);
        uint32_t filesz = snd_le32(p + 16);
        uint32_t memsz = snd_le32(p + 20);
        uint32_t dst_off = pa - info->min_address;
        uint32_t copied = 0;
        while (copied < filesz) {
            uint32_t part = filesz - copied;
            if (part > sizeof(chunk)) {
                part = sizeof(chunk);
            }
            if (file_read_full((int)fd, off + copied, chunk, part) != 0) {
                snd_log("[snd] firmware read failed seg=%u off=%x\n", i,
                        off + copied);
                (void)oa_close((int)fd);
                return -1;
            }
            for (uint32_t j = 0; j < part; j++) {
                carveout[dst_off + copied + j] = chunk[j];
            }
            copied += part;
        }
        for (uint32_t j = filesz; j < memsz; j++) {
            carveout[dst_off + j] = 0;
        }
    }
    (void)oa_close((int)fd);
    snd_barrier();
    return 0;
}

int snd_fw_build_metadata(const char *path, const snd_fw_info_t *info,
                          uint8_t *dst, uint32_t *len) {
    if (!path || !info || !dst || !len ||
        info->header_bytes + info->hash_bytes > SND_METADATA_BYTES) {
        return -1;
    }
    long fd = oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    if (file_read_full((int)fd, 0, dst, info->header_bytes) != 0 ||
        file_read_full((int)fd, info->hash_offset, dst + info->header_bytes,
                       info->hash_bytes) != 0) {
        (void)oa_close((int)fd);
        return -1;
    }
    (void)oa_close((int)fd);
    *len = info->header_bytes + info->hash_bytes;
    return 0;
}

/* ---- RPMh APPS RSC (TCS0) ---------------------------------------------- */

#define CMD_DB_PA 0x80860000ULL
#define CMD_DB_SIZE 0x00020000u
#define RSC_PA 0x18220000ULL
#define RSC_SIZE 0x00010000u
#define RSC_TCS_OFFSET 0x0d00u
#define RSC_IRQ_ENABLE 0x00u
#define RSC_IRQ_STATUS 0x04u
#define RSC_IRQ_CLEAR 0x08u
#define RSC_IRQ_BIT 1u
#define RPMH_AMC_ENABLE (1u << 16)
#define RPMH_AMC_TRIGGER (1u << 24)
#define CMD_DB_MAGIC 0x0c0330dbu
#define CMD_DB_DATA_OFFSET 144u
#define CMD_DB_RSC_OFFSET 8u
#define CMD_DB_RSC_SIZE 16u
#define CMD_DB_ENTRY_SIZE 24u
#define CMD_DB_MAX_SLAVES 8u

static uintptr_t g_cmd_db;
static uintptr_t g_rsc;
static uint32_t g_rsc_control = 0x14;
static uint32_t g_rsc_status = 0x18;
static uint32_t g_rsc_cmd_enable = 0x1c;
static uint32_t g_rsc_msg = 0x30;
static bool g_rpmh_failed;

static inline uint32_t mmio_rd(uintptr_t addr) {
    uint32_t value = *(volatile uint32_t *)addr;
    __asm__ volatile("dmb sy" ::: "memory");
    return value;
}

static inline void mmio_wr(uintptr_t addr, uint32_t value) {
    *(volatile uint32_t *)addr = value;
    snd_barrier();
}

static uint16_t cmd_db16(uint32_t off) {
    volatile uint8_t *p = (volatile uint8_t *)(g_cmd_db + off);
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint8_t cmd_db8(uint32_t off) {
    return *(volatile uint8_t *)(g_cmd_db + off);
}

static uint32_t cmd_db32(uint32_t off) {
    return mmio_rd(g_cmd_db + off);
}

static int cmd_db_find(const char *name, uint32_t *addr, uint32_t *aux_off,
                       uint32_t *aux_len) {
    if (!g_cmd_db || !name || cmd_db32(4) != CMD_DB_MAGIC) {
        return -1;
    }
    for (unsigned bank = 0; bank < CMD_DB_MAX_SLAVES; bank++) {
        uint32_t header = CMD_DB_RSC_OFFSET + bank * CMD_DB_RSC_SIZE;
        if (cmd_db16(header) == 0) {
            continue;
        }
        uint32_t start = CMD_DB_DATA_OFFSET + cmd_db16(header + 2);
        uint32_t count = cmd_db16(header + 6);
        if (start >= CMD_DB_SIZE ||
            count > (CMD_DB_SIZE - start) / CMD_DB_ENTRY_SIZE) {
            return -1;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint32_t entry = start + i * CMD_DB_ENTRY_SIZE;
            unsigned j;
            for (j = 0; j < 8u; j++) {
                uint8_t expected = (uint8_t)(j < strlen(name) ? name[j] : 0);
                if (cmd_db8(entry + j) != expected) {
                    break;
                }
            }
            if (j != 8u) {
                continue;
            }
            if (addr) {
                *addr = cmd_db32(entry + 16);
            }
            uint32_t aux = CMD_DB_DATA_OFFSET + cmd_db16(header + 4) +
                           cmd_db16(entry + 22);
            uint32_t len = cmd_db16(entry + 20);
            if (aux > CMD_DB_SIZE || len > CMD_DB_SIZE - aux ||
                (len & 1u)) {
                return -1;
            }
            if (aux_off) {
                *aux_off = aux;
            }
            if (aux_len) {
                *aux_len = len;
            }
            return 0;
        }
    }
    return -1;
}

static int rpmh_map(void) {
    if (g_rsc) {
        return 0;
    }
    long cdb = rt_map_noncache(CMD_DB_PA, CMD_DB_SIZE);
    long rsc = rt_map_device(RSC_PA, RSC_SIZE);
    if (cdb <= 0 || rsc <= 0) {
        snd_log("[snd] rpmh map failed cmd=%ld rsc=%ld\n", cdb, rsc);
        return -1;
    }
    g_cmd_db = (uintptr_t)cdb;
    g_rsc = (uintptr_t)rsc;
    uint32_t id = mmio_rd(g_rsc);
    unsigned major = (id >> 16) & 0xffu;
    if (major == 2) {
        g_rsc_control = 0x14;
        g_rsc_status = 0x18;
        g_rsc_cmd_enable = 0x1c;
        g_rsc_msg = 0x30;
    } else if (major == 3) {
        g_rsc_control = 0x24;
        g_rsc_status = 0x28;
        g_rsc_cmd_enable = 0x2c;
        g_rsc_msg = 0x34;
    } else {
        snd_log("[snd] rpmh unsupported RSC id=%08x\n", id);
        return -1;
    }
    return 0;
}

static int rpmh_sync(uintptr_t addr, uint32_t value) {
    mmio_wr(addr, value);
    for (unsigned i = 0; i < 2000u; i++) {
        if (mmio_rd(addr) == value) {
            return 0;
        }
        snd_delay_us(1);
    }
    return -1;
}

static int rpmh_write_owned(uint32_t address, uint32_t value) {
    uintptr_t tcs = g_rsc + RSC_TCS_OFFSET;
    uintptr_t msg = tcs + g_rsc_msg;
    uintptr_t irq_en = tcs + RSC_IRQ_ENABLE;
    uintptr_t irq_st = tcs + RSC_IRQ_STATUS;
    uintptr_t irq_clr = tcs + RSC_IRQ_CLEAR;
    uint32_t saved[3] = {mmio_rd(msg), mmio_rd(msg + 4), mmio_rd(msg + 8)};
    uint32_t control = mmio_rd(tcs + g_rsc_control);
    uint32_t status = mmio_rd(tcs + g_rsc_status);
    if (!(status & 1u)) {
        snd_log("[snd] rpmh TCS0 busy status=%08x\n", status);
        return -1;
    }
    if (control & (RPMH_AMC_ENABLE | RPMH_AMC_TRIGGER)) {
        if (control & RPMH_AMC_TRIGGER) {
            control &= ~RPMH_AMC_TRIGGER;
            if (rpmh_sync(tcs + g_rsc_control, control)) {
                return -1;
            }
        }
        if (control & RPMH_AMC_ENABLE) {
            control &= ~RPMH_AMC_ENABLE;
            if (rpmh_sync(tcs + g_rsc_control, control)) {
                return -1;
            }
        }
    }
    uint32_t idle = control & ~(RPMH_AMC_ENABLE | RPMH_AMC_TRIGGER);
    if (mmio_rd(irq_st) & RSC_IRQ_BIT) {
        mmio_wr(irq_clr, RSC_IRQ_BIT);
        for (unsigned i = 0; i < 1000u && (mmio_rd(irq_st) & RSC_IRQ_BIT);
             i++) {
            snd_delay_us(1);
        }
        if (mmio_rd(irq_st) & RSC_IRQ_BIT) {
            return -1;
        }
    }
    if (mmio_rd(tcs + g_rsc_cmd_enable) &&
        rpmh_sync(tcs + g_rsc_cmd_enable, 0)) {
        return -1;
    }
    if (rpmh_sync(tcs + g_rsc_control, idle)) {
        return -1;
    }
    mmio_wr(irq_clr, RSC_IRQ_BIT);
    mmio_wr(irq_en, mmio_rd(irq_en) | RSC_IRQ_BIT);
    mmio_wr(msg, 0x00010108u);
    mmio_wr(msg + 4, address);
    mmio_wr(msg + 8, value);
    if (rpmh_sync(tcs + g_rsc_cmd_enable, 1) ||
        rpmh_sync(tcs + g_rsc_control, idle | RPMH_AMC_ENABLE)) {
        return -1;
    }
    mmio_wr(tcs + g_rsc_control, idle | RPMH_AMC_ENABLE | RPMH_AMC_TRIGGER);
    for (unsigned i = 0; i < 2000u && !(mmio_rd(irq_st) & RSC_IRQ_BIT);
         i++) {
        snd_delay_us(1);
    }
    if (!(mmio_rd(irq_st) & RSC_IRQ_BIT)) {
        snd_log("[snd] rpmh IRQ timeout addr=%x val=%u\n", address, value);
        return -1;
    }
    if (rpmh_sync(tcs + g_rsc_control, idle | RPMH_AMC_ENABLE) ||
        rpmh_sync(tcs + g_rsc_control, idle) ||
        rpmh_sync(tcs + g_rsc_cmd_enable, 0)) {
        return -1;
    }
    mmio_wr(msg, saved[0]);
    mmio_wr(msg + 4, saved[1]);
    mmio_wr(msg + 8, saved[2]);
    mmio_wr(irq_clr, RSC_IRQ_BIT);
    for (unsigned i = 0; i < 1000u; i++) {
        if (!(mmio_rd(irq_st) & RSC_IRQ_BIT) &&
            (mmio_rd(tcs + g_rsc_status) & 1u)) {
            return 0;
        }
        snd_delay_us(1);
    }
    return -1;
}

static int rpmh_write(uint32_t address, uint32_t value) {
    if (g_rpmh_failed || rpmh_map() != 0) {
        return -1;
    }
    int rc = rpmh_write_owned(address, value);
    if (rc) {
        snd_log("[snd] rpmh write failed addr=%x val=%u rc=%d\n", address,
                value, rc);
    }
    return rc;
}

static int rpmh_vote_resource(const char *name, int forced_level) {
    uint32_t addr = 0, aux_off = 0, aux_len = 0;
    if (cmd_db_find(name, &addr, &aux_off, &aux_len) != 0 || !addr) {
        snd_log("[snd] rpmh resource %s missing\n", name);
        return -1;
    }
    int count = (int)(aux_len / 2u);
    int level = 0;
    for (int i = 1; i < count; i++) {
        if (!cmd_db16(aux_off + (uint32_t)i * 2u)) {
            break;
        }
        level = i;
    }
    if (forced_level >= 0) {
        level = forced_level;
    }
    if (level <= 0) {
        level = 1;
    }
    if (rpmh_write(addr, (uint32_t)level) != 0) {
        return -1;
    }
    snd_log("[snd] rpmh %s addr=%x level=%d\n", name, addr, level);
    return 0;
}

static int adsp_power_on(void) {
    if (rpmh_map() != 0) {
        return -1;
    }
    if (rpmh_vote_resource("xo.lvl", 3) != 0 ||
        rpmh_vote_resource("lcx.lvl", -1) != 0 ||
        rpmh_vote_resource("lmx.lvl", -1) != 0) {
        return -1;
    }
    return 0;
}

/* ---- TrustZone PAS 1 boot ---------------------------------------------- */

#define ADSP_PAS_ID 1u
#define SCM_PAS_INIT_IMAGE 0x201u
#define SCM_PAS_MEM_SETUP 0x202u
#define SCM_PAS_AUTH_RESET 0x205u
#define SCM_PAS_SHUTDOWN 0x206u
#define LPASS_CARVEOUT_PA SND_CARVEOUT_PA
#define LPASS_CARVEOUT_VA 0x10000000UL

static int scm_call(uint32_t fn, uint32_t info, uint64_t a, uint64_t b,
                    uint64_t c, uint64_t *res) {
    unsigned long out[4] = {0, 0, 0, 0};
    unsigned long call = (fn == 0x601u ? 0xc2000000UL : 0x42000000UL) | fn;
    long rc = -1;
    for (int retry = 0; retry < 20; retry++) {
        rc = rt_secure_call(call, info, a, b, c, out);
        if (rc != -12) {
            break;
        }
        snd_delay_ms(30);
    }
    snd_log("[snd] scm fn=%x rc=%ld r0=%lx r1=%lx\n", fn, rc, out[0], out[1]);
    if (res) {
        *res = out[1];
    }
    return (rc == 0 && out[0] == 0) ? 0 : -1;
}

static int scm_available(uint32_t arg) {
    uint64_t res = 0;
    if (scm_call(0x601u, 1u, arg, 0, 0, &res) != 0) {
        return -1;
    }
    return res == 1 ? 0 : -1;
}

static int boot_adsp_firmware(void) {
    snd_fw_info_t info;
    memset(&info, 0, sizeof(info));

    if (scm_available(0x02000601u) != 0) {
        snd_log("[snd] SCM unavailable\n");
        return -1;
    }
    static const uint32_t required[] = {0x201u, 0x202u, 0x205u};
    for (unsigned i = 0; i < sizeof(required) / sizeof(required[0]); i++) {
        if (scm_available(0x02000000u | required[i]) != 0) {
            snd_log("[snd] SCM PAS fn %x unsupported\n", required[i]);
            return -1;
        }
    }
    uint64_t adv = 0;
    if (scm_call(0x207u, 1u, ADSP_PAS_ID, 0, 0, &adv) != 0) {
        snd_log("[snd] PAS 1 unsupported\n");
        return -1;
    }
    if (adsp_power_on() != 0) {
        snd_log("[snd] ADSP power vote failed\n");
        return -1;
    }

    long meta_va = rt_dma_alloc(SND_METADATA_BYTES, 4096u);
    if (meta_va <= 0) {
        snd_log("[snd] metadata dma alloc failed rc=%ld\n", meta_va);
        return -1;
    }
    long meta_pa = rt_phys((const void *)(uintptr_t)meta_va);
    if (meta_pa <= 0) {
        snd_log("[snd] metadata phys failed rc=%ld\n", meta_pa);
        return -1;
    }
    /* Read and validate the ELF header first so failures happen before SCM. */
    long fd = oa_open(SND_FW_PATH, OA_O_RDONLY, 0);
    if (fd < 0) {
        snd_log("[snd] firmware open failed %s rc=%ld\n", SND_FW_PATH, fd);
        return -1;
    }
    oa_stat_t st;
    if (oa_fstat((int)fd, &st) != 0 || st.size < 52) {
        (void)oa_close((int)fd);
        return -1;
    }
    uint32_t total = (uint32_t)st.size;
    uint32_t hdr_len = total < 4096u ? total : 4096u;
    static uint8_t hdr[4096];
    if (file_read_full((int)fd, 0, hdr, hdr_len) != 0) {
        (void)oa_close((int)fd);
        return -1;
    }
    (void)oa_close((int)fd);
    if (fw_parse_hdr(hdr, hdr_len, total, &info) != 0) {
        snd_log("[snd] invalid ADSP ELF bytes=%u\n", total);
        return -1;
    }
    /* The PMM can hand us physical pages that still have dirty cache lines
     * from a previous owner.  Clean/invalidate those stale lines before
     * writing the metadata through the non-cacheable DMA mapping, otherwise
     * a later writeback can overwrite the metadata with old contents. */
    (void)rt_cache_flush((unsigned long)meta_va, SND_METADATA_BYTES);
    uint32_t meta_len = 0;
    if (snd_fw_build_metadata(SND_FW_PATH, &info, (uint8_t *)(uintptr_t)meta_va,
                              &meta_len) != 0) {
        return -1;
    }
    snd_log("[snd] ADSP fw bytes=%u min=%x span=%x meta=%u\n", total,
            info.min_address, info.span, meta_len);

    uint64_t res = 0;
    /* PAS_INIT_IMAGE takes two arguments (arginfo 0x82): PAS id and the
     * metadata physical address.  The size is encoded in the ELF header. */
    if (scm_call(SCM_PAS_INIT_IMAGE, 0x82u, ADSP_PAS_ID, (uint64_t)meta_pa,
                 0, &res) != 0 || res != 0) {
        snd_log("[snd] PAS init failed res=%llx\n", (unsigned long long)res);
        return -1;
    }
    if (scm_call(SCM_PAS_MEM_SETUP, 3u, ADSP_PAS_ID, LPASS_CARVEOUT_PA,
                 SND_CARVEOUT_BYTES, &res) != 0 || res != 0) {
        snd_log("[snd] PAS mem setup failed res=%llx\n",
                (unsigned long long)res);
        return -1;
    }
    long carve = rt_map_noncache(LPASS_CARVEOUT_PA, SND_CARVEOUT_BYTES);
    if (carve <= 0) {
        snd_log("[snd] carveout map failed rc=%ld\n", carve);
        return -1;
    }
    snd_fw_info_t staged;
    if (snd_fw_stage_file(SND_FW_PATH, (volatile uint8_t *)(uintptr_t)carve,
                          &staged) != 0 ||
        memcmp(&staged, &info, sizeof(info)) != 0) {
        snd_log("[snd] firmware stage failed\n");
        return -1;
    }
    snd_barrier();
    if (scm_call(SCM_PAS_AUTH_RESET, 1u, ADSP_PAS_ID, 0, 0, &res) != 0 ||
        res != 0) {
        snd_log("[snd] PAS auth failed res=%llx\n", (unsigned long long)res);
        return -1;
    }
    snd_log("[snd] PAS 1 authenticated, waiting for ADSP\n");
    return 0;
}

/* ---- SMEM / IPCC / GLINK runtime --------------------------------------- */

#define SMEM_PA 0x80900000ULL
#define SMEM_BYTES 0x200000u
#define IPCC_PA 0x408000ULL
#define IPCC_SIZE 0x1000u
#define HW_LOCK_PA 0x1f43000ULL
#define HW_LOCK_SIZE 0x1000u
#define IPCC_GLINK 0x00030000u
#define IPCC_SMP2P 0x00030002u
#define SMEM_ITEM_GLINK_DESC 478u
#define SMEM_ITEM_GLINK_TX 479u
#define SMEM_ITEM_GLINK_RX 480u
#define SMEM_ITEM_SMP2P_OUT 429u
#define SMEM_ITEM_SMP2P_STATE 443u

static uint8_t *g_smem;
static snd_smem_part_t g_part;
static uintptr_t g_ipcc;
static uintptr_t g_lock;
static uint8_t *g_smp_out;
static snd_glink_t g_link;
static int g_phase;
static uint64_t g_deadline;
static uint32_t g_spf_token;
static uint32_t g_spf_state;
static int g_spf_response;
static uint64_t g_spf_probe_at;
static bool g_failed;
static bool g_ready;
static void (*g_receive_fn)(void *ctx, const uint8_t *data, uint32_t bytes);
static void *g_receive_ctx;

static void ipcc_notify(uint32_t signal) {
    snd_barrier();
    *(volatile uint32_t *)(g_ipcc + 0x0c) = signal;
    snd_barrier();
}

static void glink_kick(void *context) {
    (void)context;
    ipcc_notify(IPCC_GLINK);
}

static uint32_t ipcc_read(void *context) {
    (void)context;
    return *(volatile uint32_t *)(g_ipcc + 0x10);
}

static void ipcc_clear(void *context, uint32_t id) {
    (void)context;
    *(volatile uint32_t *)(g_ipcc + 0x1c) = id;
    snd_barrier();
}

static void glink_channel(void *context, const char *name) {
    (void)context;
    if (name) {
        snd_log("[snd] ADSP channel=%s\n", name);
    }
}

static void adsp_receive(void *context, const uint8_t *data, uint32_t bytes) {
    (void)context;
    if (g_phase == 5) {
        int rc = snd_spf_response(data, bytes, g_spf_token, &g_spf_state);
        if (!rc) {
            g_spf_response = 1;
        } else if (rc < 0) {
            g_spf_response = -1;
        }
        return;
    }
    if (g_receive_fn) {
        g_receive_fn(g_receive_ctx, data, bytes);
    }
}

static int hw_lock(void) {
    uint64_t start = now_ns();
    do {
        *(volatile uint32_t *)g_lock = 1;
        snd_barrier();
        if (*(volatile uint32_t *)g_lock == 1) {
            return 0;
        }
        snd_delay_us(1000);
    } while (now_ns() - start < 1000000000ULL);
    return -1;
}

static void hw_unlock(void) {
    snd_barrier();
    *(volatile uint32_t *)g_lock = 0;
    snd_barrier();
}

static int prepare_smem(void) {
    if (snd_smem_partition(g_smem, SMEM_BYTES, &g_part) != 0) {
        snd_log("[snd] SMEM partition table invalid\n");
        return -1;
    }
    snd_log("[snd] SMEM partition off=%x size=%x\n", g_part.offset,
            g_part.size);
    if (hw_lock() != 0) {
        snd_log("[snd] SMEM hardware lock timeout\n");
        return -1;
    }
    uint32_t bytes = 0;
    int rc = snd_smem_find(&g_part, SMEM_ITEM_SMP2P_OUT, &g_smp_out, &bytes);
    if (rc == 1) {
        rc = snd_smem_alloc(&g_part, SMEM_ITEM_SMP2P_OUT, 340u, &g_smp_out);
        if (!rc) {
            rc = snd_smp2p_out(g_smp_out, 340u);
        }
    } else if (rc == 0) {
        if (bytes < 340u || snd_le32(g_smp_out) != 0x504d5324u ||
            (g_smp_out[4] != 1 && g_smp_out[4] != 2) ||
            snd_le16(g_smp_out + 8) != 0 ||
            snd_le16(g_smp_out + 10) != 2 ||
            snd_le16(g_smp_out + 12) != 16) {
            rc = -1;
        } else {
            unsigned n = snd_le16(g_smp_out + 14);
            if (n > 16u) {
                rc = -1;
            } else {
                unsigned i;
                for (i = 0; i < n; i++) {
                    if (!memcmp(g_smp_out + 20u + 20u * i, "master-kernel\0",
                                14)) {
                        break;
                    }
                }
                if (i == n) {
                    if (n == 16u) {
                        rc = -1;
                    } else {
                        memset(g_smp_out + 20u + 20u * n, 0, 20);
                        memcpy(g_smp_out + 20u + 20u * n, "master-kernel", 13);
                        snd_barrier();
                        snd_put16(g_smp_out + 14, (uint16_t)(n + 1u));
                    }
                }
            }
        }
    }
    uint8_t *p = 0;
    uint32_t item_bytes = 0;
    if (!rc) {
        rc = snd_smem_alloc(&g_part, SMEM_ITEM_GLINK_DESC, 32u, &p);
    }
    if (!rc) {
        rc = snd_smem_alloc(&g_part, SMEM_ITEM_GLINK_TX, SND_FIFO_BYTES, &p);
    }
    (void)item_bytes;
    hw_unlock();
    if (!rc) {
        ipcc_notify(IPCC_SMP2P);
    }
    return rc;
}

static int smp_state(uint32_t *state) {
    uint8_t *p = 0;
    uint32_t bytes = 0;
    (void)snd_ipcc_take(ipcc_read, ipcc_clear, 0);
    int rc = snd_smem_find(&g_part, SMEM_ITEM_SMP2P_STATE, &p, &bytes);
    if (rc) {
        return rc;
    }
    rc = snd_smp2p_state(p, bytes, state);
    if (rc < 0) {
        return rc;
    }
    if (bytes >= 20u && g_smp_out && (p[5] & g_smp_out[5] & 1u)) {
        uint32_t flags = snd_le32(g_smp_out + 16);
        uint32_t ack = (snd_le32(p + 16) & 1u) << 1;
        if ((flags & 2u) != ack) {
            snd_put32(g_smp_out + 16, (flags & ~2u) | ack);
            ipcc_notify(IPCC_SMP2P);
        }
    }
    return rc;
}

static int reset_glink_desc(void) {
    uint8_t *desc = 0;
    uint32_t bytes = 0;
    int rc = snd_smem_find(&g_part, SMEM_ITEM_GLINK_DESC, &desc, &bytes);
    if (rc || bytes != 32u) {
        return rc ? rc : -1;
    }
    memset(desc, 0, bytes);
    snd_barrier();
    return 0;
}

static int start_glink(void) {
    uint8_t *desc = 0;
    uint8_t *tx = 0;
    uint8_t *rx = 0;
    uint32_t bytes = 0;
    int rc = snd_smem_find(&g_part, SMEM_ITEM_GLINK_DESC, &desc, &bytes);
    if (rc || bytes != 32u) {
        return rc ? rc : -1;
    }
    rc = snd_smem_find(&g_part, SMEM_ITEM_GLINK_TX, &tx, &bytes);
    if (rc || bytes != SND_FIFO_BYTES) {
        return rc ? rc : -1;
    }
    rc = snd_smem_find(&g_part, SMEM_ITEM_GLINK_RX, &rx, &bytes);
    if (rc || bytes != SND_FIFO_BYTES) {
        return rc ? rc : -1;
    }
    memset(&g_link, 0, sizeof(g_link));
    g_link.desc = (volatile uint32_t *)desc;
    g_link.tx = tx;
    g_link.rx = rx;
    g_link.fifo_bytes = bytes;
    g_link.kick = glink_kick;
    g_link.receive = adsp_receive;
    g_link.channel = glink_channel;
    /* Only AP-owned indices are reset; the DSP owns indices 0 and 3. */
    g_link.desc[1] = 0;
    g_link.desc[2] = 0;
    snd_barrier();
    return snd_glink_start(&g_link);
}

static void fail(const char *reason) {
    if (!g_failed) {
        snd_log("[snd] ADSP failure: %s\n", reason);
    }
    g_failed = true;
    g_ready = false;
    g_phase = -1;
}

int snd_adsp_glink_send(const uint8_t *data, uint32_t bytes) {
    return snd_glink_send(&g_link, data, bytes);
}

int snd_transport_send(void *context, const uint8_t *data, uint32_t bytes) {
    (void)context;
    return snd_adsp_glink_send(data, bytes);
}

void snd_adsp_register_receive(void (*fn)(void *ctx, const uint8_t *data,
                                          uint32_t bytes),
                               void *ctx) {
    g_receive_fn = fn;
    g_receive_ctx = ctx;
}

int snd_adsp_ready(void) { return g_ready && !g_failed; }
int snd_adsp_failed(void) { return g_failed ? 1 : 0; }

int snd_adsp_state(uint32_t *out) {
    uint32_t state = 0;
    if (!g_smem) {
        if (out) {
            *out = 0;
        }
        return -1;
    }
    int rc = smp_state(&state);
    if (out) {
        *out = state;
    }
    return rc;
}

void snd_adsp_poll(void) {
    if (g_failed) {
        return;
    }
    if (!g_phase) {
        if (snd_checkpoint("SMEM-map")) {
            fail("checkpoint");
            return;
        }
        long smem = rt_map_noncache(SMEM_PA, SMEM_BYTES);
        long ipcc = rt_map_device(IPCC_PA, IPCC_SIZE);
        long lock = rt_map_device(HW_LOCK_PA, HW_LOCK_SIZE);
        if (smem <= 0 || ipcc <= 0 || lock <= 0) {
            fail("mapping failed");
            return;
        }
        g_smem = (uint8_t *)(uintptr_t)smem;
        g_ipcc = (uintptr_t)ipcc;
        g_lock = (uintptr_t)lock;
        if (prepare_smem() != 0) {
            fail("SMEM prepare failed");
            return;
        }
        g_phase = 1;
        g_deadline = snd_now_ms() + 500u;
        return;
    }
    uint32_t state = 0;
    int rc = smp_state(&state);
    if (g_phase >= 2 && !rc && (state & 1u)) {
        fail("ADSP fatal signal");
        return;
    }
    uint64_t now = snd_now_ms();
    if (g_phase == 1) {
        if (now >= g_deadline || (!rc && state)) {
            if (!rc && state) {
                uint64_t res = 0;
                snd_log("[snd] resetting ADSP state=%x\n", state);
                if (scm_call(SCM_PAS_SHUTDOWN, 1u, ADSP_PAS_ID, 0, 0,
                             &res) != 0 ||
                    res != 0) {
                    snd_log("[snd] PAS shutdown failed res=%llx\n",
                            (unsigned long long)res);
                }
                if (reset_glink_desc() != 0) {
                    fail("GLINK reset failed");
                    return;
                }
            }
            if (boot_adsp_firmware() != 0) {
                fail("ADSP firmware boot failed");
                return;
            }
            g_phase = 2;
            g_deadline = now + 15000u;
            ipcc_notify(IPCC_SMP2P);
        }
        return;
    }
    if (g_phase == 2) {
        if (!rc && (state & 2u)) {
            snd_log("[snd] ADSP ready state=%x\n", state);
            g_phase = 3;
            g_deadline = now + 5000u;
        } else if (now >= g_deadline) {
            fail("ADSP ready timeout");
        }
        return;
    }
    if (g_phase == 3) {
        rc = start_glink();
        if (rc < 0) {
            fail("GLINK FIFO invalid");
        } else if (!rc) {
            snd_log("[snd] GLINK started\n");
            g_phase = 4;
            g_deadline = now + 5000u;
        } else if (now >= g_deadline) {
            fail("DSP RX FIFO not published");
        }
        return;
    }
    if (snd_glink_poll(&g_link) != 0) {
        snd_log("[snd] GLINK failure cmd=%u p1=%u p2=%x\n", g_link.last_cmd,
                g_link.last_p1, g_link.last_p2);
        fail("GLINK protocol failure");
        return;
    }
    if (g_phase == 4) {
        if (snd_glink_ready(&g_link)) {
            snd_log("[snd] adsp_apps open cid=%u\n", g_link.remote_cid);
            g_phase = 5;
            g_deadline = now + 15000u;
            g_spf_response = 0;
            g_spf_probe_at = 0;
            g_spf_token = 0;
            g_spf_state = 0;
        } else if (now >= g_deadline) {
            fail("adsp_apps handshake timeout");
        }
        return;
    }
    if (g_phase == 5) {
        if (g_spf_response > 0 && g_spf_state) {
            snd_log("[snd] AudioReach SPF online state=%u\n", g_spf_state);
            g_phase = 6;
            g_ready = true;
            return;
        }
        if (now >= g_deadline) {
            fail("AudioReach SPF response timeout");
            return;
        }
        /* AudioReach may still be registering its GPR service when
         * adsp_apps first opens.  Retry timed-out probes as well as
         * responses with state 0 so a dropped early query is recovered. */
        if (g_spf_probe_at && now - g_spf_probe_at >= 250u) {
            g_spf_response = 0;
            g_spf_probe_at = 0;
            g_spf_token++;
        }
        if (!g_spf_response && !g_spf_probe_at) {
            uint8_t packet[40];
            snd_spf_request(packet, g_spf_token);
            int src = snd_glink_send(&g_link, packet, sizeof(packet));
            if (src < 0) {
                fail("SPF query send failed");
                return;
            }
            if (!src) {
                g_spf_probe_at = now;
            }
        }
        return;
    }
}

int snd_adsp_glink_started(void) { return g_phase >= 4; }
uint32_t snd_adsp_last_cmd(void) { return g_link.last_cmd; }
uint16_t snd_adsp_last_p1(void) { return g_link.last_p1; }
uint32_t snd_adsp_last_p2(void) { return g_link.last_p2; }
