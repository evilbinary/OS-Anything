/* SPDX-License-Identifier: GPL-2.0-only */
/* Board identity of the WCN6855 radio: firmware profile, SoC serial and the
 * board-2 container entry chosen from the PCI and QMI identity. */
#include "wcn_board.h"
#include "wcn_util.h"
#include "runtime.h"
#include "libuser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FW_DIR "/fat/etc/firmware/ath11k/WCN6855/hw2.1/"

static uint16_t pci_subsystem_vendor = 0x17cb;
static uint16_t pci_subsystem_device = 0x0108;

int wcn_board_qcnfa765(uint32_t subsystem) {
    /* Gaokun3 uses the common WCN6855 images for the soldered module. */
    (void)subsystem;
    return 0;
}

/* SC8280XP QFPROM rows the PBL prints at boot: JTAG id @0x786130, device
 * serial number @0x786134, OEM id @0x786138, all inside the efuse@784000
 * window.  The serial is per-device and is the same value Linux exposes as
 * /sys/devices/soc0/serial_number. */
#define QFPROM_PHYS       0x00786000u
#define QFPROM_SERIAL_OFF 0x134u
#define QFPROM_OEMID_OFF  0x138u

uint64_t wcn_board_cpu_id(void) {
    static uint64_t cpu_id;
    static int probed;
    volatile uint32_t *row;
    uint32_t serial, oem;
    long va;

    if (probed)
        return cpu_id;
    probed = 1;
    va = rt_map_device(QFPROM_PHYS, 0x1000u);
    if (va <= 0) {
        wcn_log("wcn: QFPROM map failed rc=%ld; SoC serial unavailable\n", va);
        return 0;
    }
    row = (volatile uint32_t *)(uintptr_t)((unsigned long)va +
                                          QFPROM_SERIAL_OFF);
    serial = row[0];
    oem = row[1];
    /* All-ones/zero means the fuse row is secure-blocked or unprogrammed. */
    if (serial == 0 || serial == 0xffffffffu)
        return 0;
    cpu_id = ((uint64_t)oem << 32) | serial;
    return cpu_id;
}

/* An explicit bdf variant from wlan.json overrides the default lookup. */
static char config_variant[32];

int wcn_board_set_config_variant(const char *variant) {
    unsigned n = 0;
    if (!variant || !variant[0]) {
        config_variant[0] = 0;
        return 0;
    }
    while (variant[n]) {
        char c = variant[n];
        if (n >= sizeof(config_variant) - 1 ||
            !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return -1;
        n++;
    }
    memcpy(config_variant, variant, n);
    config_variant[n] = 0;
    return 0;
}

static int board_variant(char *out, unsigned size) {
    unsigned n = 0;
    if (!config_variant[0])
        return 0;
    while (config_variant[n])
        n++;
    if (!n || n >= size)
        return -1;
    memcpy(out, config_variant, n + 1);
    return 1;
}

void wcn_board_set_subsystem(uint16_t vendor, uint16_t device) {
    pci_subsystem_vendor = vendor;
    pci_subsystem_device = device;
}

static uint32_t word(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int contains(const char *text, const char *part) {
    size_t length = strlen(part);
    if (!length) return 1;
    for (; *text; text++)
        if (!strncmp(text, part, length)) return 1;
    return 0;
}

static void hex16(uint16_t value, char out[5]) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 4; i++)
        out[i] = digits[(value >> (12 - i * 4)) & 15];
    out[4] = 0;
}

uint8_t *wcn_read_file(const char *path, unsigned limit, unsigned *size) {
    oa_stat_t st;
    if (size)
        *size = 0;
    if (!path || !size || limit == 0)
        return NULL;
    if (oa_stat(path, &st) != 0 || st.size == 0 || st.size > limit)
        return NULL;
    unsigned total = (unsigned)st.size;
    long fd = oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0)
        return NULL;
    uint8_t *data = malloc(total + 1);
    if (!data) {
        (void)oa_close((int)fd);
        return NULL;
    }
    unsigned done = 0;
    while (done < total) {
        long n = oa_read((int)fd, data + done, total - done);
        if (n <= 0)
            break;
        done += (unsigned)n;
    }
    (void)oa_close((int)fd);
    if (done != total) {
        free(data);
        return NULL;
    }
    data[total] = 0;
    *size = total;
    return data;
}

static const uint8_t *select_entry(const uint8_t *data, unsigned bytes,
                                  const char *name, unsigned outer, unsigned *size) {
    static const char magic[] = "QCA-ATH11K-BOARD";
    unsigned pos = (sizeof(magic) + 3) & ~3u;
    if (bytes < pos || memcmp(data, magic, sizeof(magic))) return NULL;
    while (bytes - pos >= 8) {
        unsigned id = word(data + pos), n = word(data + pos + 4); pos += 8;
        if (n > bytes - pos || n > 0xfffffffcu) return NULL;
        unsigned padded = (n + 3) & ~3u;
        if (padded > bytes - pos) return NULL;
        if (id == outer) {
            unsigned off = 0; int match = 0;
            while (n - off >= 8) {
                unsigned type = word(data + pos + off), len = word(data + pos + off + 4);
                off += 8;
                if (len > n - off || len > 0xfffffffcu || ((len + 3) & ~3u) > n - off) return NULL;
                const uint8_t *value = data + pos + off;
                if (type == 0 && strlen(name) == len && !memcmp(value, name, len)) match = 1;
                if (type == 1 && match && len && len <= 256 * 1024) {
                    *size = len; return value;
                }
                off += (len + 3) & ~3u;
            }
        }
        pos += padded;
    }
    return NULL;
}

/* Some WCN6855 cards use a new subsystem device number before the matching
 * board-2.bin entry is shipped.  The subsystem vendor and QMI identity still
 * select the board calibration family, so permit a deterministic fallback to
 * an entry from that vendor.  Keep this separate from the exact lookup above:
 * an exact match always wins and an unrelated vendor is never selected. */
static const uint8_t *select_vendor_entry(const uint8_t *data, unsigned bytes,
        uint16_t vendor, unsigned chip, unsigned board, unsigned outer,
        unsigned *size) {
    static const char prefix[] = "bus=pci,vendor=17cb,device=1103,";
    static const char magic[] = "QCA-ATH11K-BOARD";
    char vendor_tag[32], qmi_tag[64], candidate[256];
    char vendor_hex[5];
    unsigned pos = (sizeof(magic) + 3) & ~3u;
    hex16(vendor, vendor_hex);
    int n = snprintf(vendor_tag, sizeof(vendor_tag),
            "subsystem-vendor=%s,", vendor_hex);
    int q = snprintf(qmi_tag, sizeof(qmi_tag),
            "qmi-chip-id=%u,qmi-board-id=%u", chip, board);
    if (n <= 0 || (size_t)n >= sizeof(vendor_tag) || q <= 0 ||
            (size_t)q >= sizeof(qmi_tag) || bytes < pos ||
            memcmp(data, magic, sizeof(magic)))
        return NULL;
    while (bytes - pos >= 8) {
        unsigned id = word(data + pos), nbytes = word(data + pos + 4);
        pos += 8;
        if (nbytes > bytes - pos || nbytes > 0xfffffffcu)
            return NULL;
        unsigned padded = (nbytes + 3) & ~3u;
        if (padded > bytes - pos)
            return NULL;
        if (id == outer) {
            unsigned off = 0;
            int match = 0;
            while (nbytes - off >= 8) {
                unsigned type = word(data + pos + off);
                unsigned len = word(data + pos + off + 4);
                off += 8;
                if (len > nbytes - off || len > 0xfffffffcu ||
                        ((len + 3) & ~3u) > nbytes - off)
                    return NULL;
                const uint8_t *value = data + pos + off;
                if (type == 0 && len < sizeof(candidate)) {
                    memcpy(candidate, value, len);
                    candidate[len] = 0;
                    match = !strncmp(candidate, prefix, sizeof(prefix) - 1) &&
                            contains(candidate, vendor_tag) &&
                            contains(candidate, qmi_tag);
                }
                if (type == 1 && match && len && len <= 256 * 1024) {
                    *size = len;
                    return value;
                }
                off += (len + 3) & ~3u;
            }
        }
        pos += padded;
    }
    return NULL;
}

uint8_t *wcn_board_data(unsigned chip, unsigned board, int regdb, unsigned *size) {
    unsigned bytes;
    uint8_t *file = wcn_read_file(FW_DIR "board-2.bin", 16 * 1024 * 1024, &bytes);
    const uint8_t *entry = NULL;
    char name[192], generic_name[192], vendor_hex[5], device_hex[5];
    size_t used;
    int variant_requested = 0;

    hex16(pci_subsystem_vendor, vendor_hex);
    hex16(pci_subsystem_device, device_hex);
    snprintf(generic_name, sizeof(generic_name),
            "bus=pci,vendor=17cb,device=1103,subsystem-vendor=%s,subsystem-device=%s,qmi-chip-id=%u,qmi-board-id=%u",
            vendor_hex, device_hex, chip, board);
    memcpy(name, generic_name, sizeof(name));
    used = strlen(generic_name);
    if (!regdb) {
        char variant[32];
        int selected = board_variant(variant, sizeof(variant));
        if (selected < 0) {
            wcn_log("wcn: invalid wlan.json board; using generic BDF\n");
        } else if (selected > 0) {
            variant_requested = 1;
            snprintf(name + used, sizeof(name) - used, ",variant=%s", variant);
            wcn_log("wcn: BDF variant=%s (wlan.json)\n", variant);
        } else if (!WCN_BOARD_QCNFA765_BY_SUBSYSTEM && chip == 2 && board == 255) {
            /* hw2.0 parts report QMI chip-id 2. linux-firmware keys the
             * Huawei gaokun3 calibration (HW_GK3) under this identity;
             * select it from QMI so deployment needs no board override. */
            variant_requested = 1;
            snprintf(name + used, sizeof(name) - used, ",variant=%s", "HW_GK3");
            wcn_log("wcn: BDF variant=HW_GK3 (QMI chip=%u board=%u default)\n",
                    chip, board);
        }
    }
    if (file) entry = select_entry(file, bytes, name, regdb ? 1 : 0, size);
    if (!entry && !regdb && file && variant_requested) {
        /* Variant calibration is chip-id specific. Never reuse another
         * chip's variant; keep WLAN available with this chip's exact entry. */
        entry = select_entry(file, bytes, generic_name, 0, size);
        if (entry)
            wcn_log("wcn: BDF variant unavailable for chip=%u; using generic lookup\n",
                    chip);
    }
    if (!entry && !regdb && file && !variant_requested) {
        /* The exact subsystem is absent from older board-2.bin files. */
        entry = select_vendor_entry(file, bytes, pci_subsystem_vendor,
                chip, board, 0, size);
        if (entry)
            wcn_log("wcn: BDF exact subsystem %04x:%04x missing; using vendor calibration fallback\n",
                    pci_subsystem_vendor, pci_subsystem_device);
    }
    if (!entry && regdb && file) entry = select_entry(file, bytes, "bus=pci", 1, size);
    uint8_t *result = NULL;
    if (entry) {
        result = malloc(*size);
        if (result) {
            memcpy(result, entry, *size);
            wcn_log("wcn: %s selected bytes=%u lookup=%s\n",
                    regdb ? "regdb" : "BDF", *size, name);
        }
    }
    free(file);
    if (!result && regdb) result = wcn_read_file(FW_DIR "regdb.bin", 256 * 1024, size);
    if (!result) { *size = 0; wcn_log("wcn: missing %s for %s\n", regdb ? "regdb" : "BDF", name); }
    return result;
}
