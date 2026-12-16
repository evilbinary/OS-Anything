/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "fat32.h"
#include "block.h"


#define FAT32_BASE_LBA 16384
#define FAT32_SECTOR_SIZE 512
#define FAT32_HANDLES 128
#define FAT32_ATTR_DIR 0x10
#define FAT32_ATTR_VOLUME 0x08
#define FAT32_ATTR_LFN 0x0F
#define FAT32_CLUSTER_END 0x0FFFFFF8U

typedef struct {
    int used;
    unsigned int first_cluster;
    unsigned int size;
    unsigned int attr;
    unsigned long entry_lba;
    unsigned int entry_off;
    unsigned int read_cluster;
    unsigned long read_index;
} fat32_handle_t;

static int g_ready;
static int g_dev;
static unsigned int g_fat_start;
static unsigned int g_fat_size;
static unsigned int g_num_fats;
static unsigned int g_data_start;
static unsigned int g_cluster_size;
static unsigned int g_total_clusters;
static unsigned int g_root_cluster;
static int g_root_handle;
static fat32_handle_t g_handles[FAT32_HANDLES];
static unsigned char g_sector[FAT32_SECTOR_SIZE] __attribute__((aligned(16)));
static unsigned long g_sector_lba;
static int g_sector_valid;

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);

static unsigned int rd16(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

/* One-sector cache: 40-byte fs_read chunks would otherwise rescan the FAT
 * and re-read the same data sector through the polling SDHCI driver. */
static int fat_sector_load(unsigned long lba) {
    if (g_sector_valid && g_sector_lba == lba) {
        return 0;
    }
    if (block_read(g_dev, lba, 1, g_sector) != 0) {
        g_sector_valid = 0;
        return -5;
    }
    g_sector_lba = lba;
    g_sector_valid = 1;
    return 0;
}

static int fat_sector_store(unsigned long lba, const unsigned char *data) {
    g_sector_valid = 0;
    return block_write(g_dev, lba, 1, data) == 0 ? 0 : -5;
}

static char lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static int name_equal(const char *a, const char *b) {
    while (*a && *b) {
        if (lower(*a) != lower(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_FAT32_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int short_checksum(const unsigned char *entry) {
    int sum = 0;
    for (int i = 0; i < 11; i++) {
        sum = (((sum & 1) << 7) + (sum >> 1) + entry[i]) & 0xFF;
    }
    return sum;
}

static void lfn_to_name(const unsigned short *units, int count, char *out) {
    int n = 0;
    for (int i = 0; i < count && n < OA_FAT32_NAME_MAX; i++) {
        unsigned short unit = units[i];
        if (unit == 0 || unit == 0xFFFF) {
            break;
        }
        out[n++] = unit < 128 ? (char)unit : '?';
    }
    out[n] = 0;
}

static int handle_for(unsigned int cluster, unsigned int size, unsigned int attr,
                      unsigned long entry_lba, unsigned int entry_off) {
    for (int i = 0; i < FAT32_HANDLES; i++) {
        if (g_handles[i].used && g_handles[i].first_cluster == cluster &&
            g_handles[i].size == size && g_handles[i].attr == attr) {
            g_handles[i].entry_lba = entry_lba;
            g_handles[i].entry_off = entry_off;
            g_handles[i].read_cluster = 0;
            g_handles[i].read_index = 0;
            return i;
        }
    }
    for (int i = 0; i < FAT32_HANDLES; i++) {
        if (!g_handles[i].used) {
            g_handles[i].used = 1;
            g_handles[i].first_cluster = cluster;
            g_handles[i].size = size;
            g_handles[i].attr = attr;
            g_handles[i].entry_lba = entry_lba;
            g_handles[i].entry_off = entry_off;
            return i;
        }
    }
    return -24;
}

static unsigned int fat_next(unsigned int cluster) {
    unsigned long offset = (unsigned long)cluster * 4UL;
    unsigned long lba = g_fat_start + offset / FAT32_SECTOR_SIZE;
    unsigned long within = offset % FAT32_SECTOR_SIZE;
    if (fat_sector_load(lba) != 0) {
        return 0;
    }
    return rd32(g_sector + within) & 0x0FFFFFFFU;
}

static void wr32(unsigned char *p, unsigned int value) {
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
    p[2] = (unsigned char)((value >> 16) & 0xFF);
    p[3] = (unsigned char)((value >> 24) & 0xFF);
}

static int fat_set(unsigned int cluster, unsigned int value) {
    if (cluster < 2 || cluster >= g_total_clusters + 2) {
        return -22;
    }
    unsigned long offset = (unsigned long)cluster * 4UL;
    unsigned long first = g_fat_start + offset / FAT32_SECTOR_SIZE;
    unsigned long within = offset % FAT32_SECTOR_SIZE;
    for (unsigned int copy = 0; copy < g_num_fats; copy++) {
        unsigned long lba = first + copy * g_fat_size;
        if (fat_sector_load(lba) != 0) {
            return -5;
        }
        wr32(g_sector + within, value & 0x0FFFFFFFU);
        if (fat_sector_store(lba, g_sector) != 0) {
            return -5;
        }
    }
    return 0;
}

static int fat_alloc_cluster(unsigned int *out) {
    for (unsigned int cluster = 2; cluster < g_total_clusters + 2; cluster++) {
        if (fat_next(cluster) == 0) {
            int rc = fat_set(cluster, 0x0FFFFFFFU);
            if (rc < 0) {
                return rc;
            }
            *out = cluster;
            return 0;
        }
    }
    return -28;
}

static int fat_free_chain(unsigned int first) {
    unsigned int cluster = first;
    unsigned int guard = 0;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
        unsigned int next = fat_next(cluster);
        int rc = fat_set(cluster, 0);
        if (rc < 0) {
            return rc;
        }
        if (next >= FAT32_CLUSTER_END) {
            break;
        }
        cluster = next;
    }
    return 0;
}

static int zero_cluster(unsigned int cluster) {
    unsigned char zero[FAT32_SECTOR_SIZE] = {0};
    unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
    unsigned long lba = g_data_start +
                        (unsigned long)(cluster - 2) * sectors;
    for (unsigned int i = 0; i < sectors; i++) {
        if (fat_sector_store(lba + i, zero) != 0) {
            return -5;
        }
    }
    return 0;
}

static int make_short_name(const char *name, unsigned char out[11]) {
    int len = 0;
    while (name[len]) {
        len++;
    }
    int dot = -1;
    for (int i = 0; i < len; i++) {
        if (name[i] == '.') {
            if (dot >= 0) {
                return -36;
            }
            dot = i;
        }
    }
    int base_len = dot < 0 ? len : dot;
    int ext_len = dot < 0 ? 0 : len - dot - 1;
    if (base_len < 1 || base_len > 8 || ext_len > 3) {
        return -36;
    }
    for (int i = 0; i < 11; i++) {
        out[i] = ' ';
    }
    for (int i = 0; i < base_len; i++) {
        char c = name[i];
        if (c == ' ' || c == '"' || c == '*' || c == '/' || c == ':' ||
            c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') {
            return -36;
        }
        out[i] = (unsigned char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    for (int i = 0; i < ext_len; i++) {
        char c = name[dot + 1 + i];
        if (c == ' ' || c == '"' || c == '*' || c == '/' || c == ':' ||
            c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') {
            return -36;
        }
        out[8 + i] = (unsigned char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    return 0;
}

static int short_equal(const unsigned char *a, const unsigned char *b) {
    for (int i = 0; i < 11; i++) {
        char ca = (char)a[i];
        char cb = (char)b[i];
        if (ca >= 'a' && ca <= 'z') {
            ca = (char)(ca - 32);
        }
        if (cb >= 'a' && cb <= 'z') {
            cb = (char)(cb - 32);
        }
        if (ca != cb) {
            return 0;
        }
    }
    return 1;
}

static int dir_find_short(int parent, const unsigned char short11[11],
                          unsigned long *entry_lba, unsigned int *entry_off,
                          unsigned int *cluster_out, unsigned int *size_out,
                          unsigned int *attr_out) {
    if (parent < 0 || parent >= FAT32_HANDLES || !g_handles[parent].used) {
        return -22;
    }
    fat32_handle_t *dir = &g_handles[parent];
    if ((dir->attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }
    unsigned int cluster = dir->first_cluster;
    unsigned int guard = 0;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
        unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
        for (unsigned int sector = 0; sector < sectors; sector++) {
            unsigned long lba = g_data_start +
                                (unsigned long)(cluster - 2) * sectors + sector;
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
            for (int e = 0; e < 16; e++) {
                unsigned char *entry = g_sector + e * 32;
                if (entry[0] == 0x00) {
                    return -2;
                }
                if (entry[0] == 0xE5) {
                    continue;
                }
                unsigned int attr = entry[11];
                if (attr == FAT32_ATTR_LFN || (attr & FAT32_ATTR_VOLUME)) {
                    continue;
                }
                if (short_equal(entry, short11)) {
                    *entry_lba = lba;
                    *entry_off = (unsigned int)e * 32;
                    *cluster_out = ((unsigned int)rd16(entry + 20) << 16) |
                                   rd16(entry + 26);
                    *size_out = rd32(entry + 28);
                    *attr_out = attr;
                    return 0;
                }
            }
        }
        cluster = fat_next(cluster);
    }
    return -2;
}

static int dir_iter(int handle, unsigned long index, char *name, int *type,
                    unsigned int *size, unsigned int *cluster_out,
                    unsigned long *entry_lba, unsigned int *entry_off);

static int dir_find_name(int parent, const char *name,
                         unsigned long *entry_lba, unsigned int *entry_off,
                         unsigned int *cluster_out, unsigned int *size_out,
                         unsigned int *attr_out) {
    for (unsigned long i = 0;; i++) {
        char existing[OA_FAT32_NAME_MAX + 1];
        int type = 0;
        unsigned int size = 0;
        unsigned int cluster = 0;
        unsigned long lba = 0;
        unsigned int off = 0;
        int rc = dir_iter(parent, i, existing, &type, &size, &cluster, &lba,
                          &off);
        if (rc < 0) {
            return rc;
        }
        if (rc == 0) {
            break;
        }
        if (name_equal(existing, name)) {
            if (entry_lba) {
                *entry_lba = lba;
            }
            if (entry_off) {
                *entry_off = off;
            }
            *cluster_out = cluster;
            *size_out = size;
            *attr_out = type == OA_FAT32_TYPE_DIR ? FAT32_ATTR_DIR : 0x20;
            return 0;
        }
    }
    return -2;
}

static int update_entry(fat32_handle_t *handle);

static int fill_tail(unsigned int cluster) {
    unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
    unsigned long base = g_data_start + (unsigned long)(cluster - 2) * sectors;
    int filling = 0;
    for (unsigned int sector = 0; sector < sectors; sector++) {
        if (fat_sector_load(base + sector) != 0) {
            return -5;
        }
        int changed = 0;
        for (int e = 0; e < 16; e++) {
            unsigned char *entry = g_sector + e * 32;
            if (!filling && entry[0] == 0x00) {
                filling = 1;
            }
            if (filling && entry[0] != 0xE5) {
                entry[0] = 0xE5;
                changed = 1;
            }
        }
        if (changed && fat_sector_store(base + sector, g_sector) != 0) {
            return -5;
        }
    }
    return 0;
}

static int find_free_run(int parent, unsigned int count, unsigned long *entry_lba,
                         unsigned int *entry_off) {
    if (count == 0 || count > 16) {
        return -22;
    }
    fat32_handle_t *dir = &g_handles[parent];
    if (dir->first_cluster < 2) {
        int rc = fat_alloc_cluster(&dir->first_cluster);
        if (rc < 0) {
            return rc;
        }
        rc = zero_cluster(dir->first_cluster);
        if (rc < 0) {
            fat_free_chain(dir->first_cluster);
            dir->first_cluster = 0;
            return rc;
        }
        rc = update_entry(dir);
        if (rc < 0) {
            return rc;
        }
    }
    unsigned int cluster = dir->first_cluster;
    unsigned int last = 0;
    unsigned int guard = 0;
    int end_seen = 0;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
        unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
        for (unsigned int sector = 0; sector < sectors; sector++) {
            unsigned long lba = g_data_start +
                                (unsigned long)(cluster - 2) * sectors + sector;
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
            int run = 0;
            int start = -1;
            int saw_zero = 0;
            for (int e = 0; e < 16; e++) {
                unsigned char first = g_sector[e * 32];
                if (first == 0x00) {
                    saw_zero = 1;
                }
                if (first == 0x00 || first == 0xE5) {
                    if (run == 0) {
                        start = e;
                    }
                    run++;
                    if ((unsigned int)run >= count) {
                        *entry_lba = lba;
                        *entry_off = (unsigned int)start * 32;
                        return 0;
                    }
                } else {
                    run = 0;
                }
            }
            if (saw_zero) {
                end_seen = 1;
                break;
            }
        }
        last = cluster;
        if (end_seen) {
            break;
        }
        cluster = fat_next(cluster);
    }
    if (last == 0) {
        return -28;
    }
    if (fill_tail(last) != 0) {
        return -5;
    }
    unsigned int fresh = 0;
    int rc = fat_alloc_cluster(&fresh);
    if (rc < 0) {
        return rc;
    }
    rc = zero_cluster(fresh);
    if (rc < 0) {
        fat_free_chain(fresh);
        return rc;
    }
    rc = fat_set(last, fresh);
    if (rc < 0) {
        fat_free_chain(fresh);
        return rc;
    }
    *entry_lba = g_data_start +
                 (unsigned long)(fresh - 2) * (g_cluster_size / FAT32_SECTOR_SIZE);
    *entry_off = 0;
    return 0;
}

static void put_cluster(unsigned char *entry, unsigned int cluster) {
    entry[20] = (unsigned char)((cluster >> 16) & 0xFF);
    entry[21] = (unsigned char)((cluster >> 24) & 0xFF);
    entry[26] = (unsigned char)(cluster & 0xFF);
    entry[27] = (unsigned char)((cluster >> 8) & 0xFF);
}

static int update_entry(fat32_handle_t *handle) {
    if (handle->entry_lba == 0) {
        return 0;
    }
    if (fat_sector_load(handle->entry_lba) != 0) {
        return -5;
    }
    unsigned char *entry = g_sector + handle->entry_off;
    put_cluster(entry, handle->first_cluster);
    wr32(entry + 28, handle->size);
    return fat_sector_store(handle->entry_lba, g_sector);
}

static int write_entry_bytes(unsigned long lba, unsigned int off,
                             const unsigned char *entry) {
    if (fat_sector_load(lba) != 0) {
        return -5;
    }
    memcpy(g_sector + off, entry, 32);
    return fat_sector_store(lba, g_sector);
}

static void entry_advance(unsigned long *lba, unsigned int *off) {
    *off += 32;
    if (*off >= FAT32_SECTOR_SIZE) {
        *off = 0;
        (*lba)++;
    }
}

static void make_alias(const char *name, int index, unsigned char out[11]) {
    for (int i = 0; i < 11; i++) {
        out[i] = ' ';
    }
    int len = 0;
    int dot = -1;
    while (name[len]) {
        if (name[len] == '.') {
            dot = len;
        }
        len++;
    }
    int base_len = dot < 0 ? len : dot;
    int n = 0;
    for (int i = 0; i < base_len && n < 5; i++) {
        char c = name[i];
        if (c == ' ' || c == '"' || c == '*' || c == '/' || c == ':' ||
            c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') {
            continue;
        }
        out[n++] = (unsigned char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    while (n < 5) {
        out[n++] = '_';
    }
    out[5] = '~';
    out[6] = (unsigned char)('0' + (index / 10) % 10);
    out[7] = (unsigned char)('0' + index % 10);
    if (dot >= 0 && dot + 1 < len) {
        int e = 0;
        for (int i = dot + 1; i < len && e < 3; i++) {
            char c = name[i];
            if (c == ' ' || c == '"' || c == '*' || c == '/' || c == ':' ||
                c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') {
                continue;
            }
            out[8 + e++] = (unsigned char)(c >= 'a' && c <= 'z' ? c - 32 : c);
        }
    }
}

static int choose_short_name(int parent, const char *name,
                             unsigned char short11[11]) {
    if (make_short_name(name, short11) == 0) {
        return 0;
    }
    for (int index = 1; index <= 99; index++) {
        make_alias(name, index, short11);
        unsigned long lba = 0;
        unsigned int off = 0;
        unsigned int cluster = 0;
        unsigned int size = 0;
        unsigned int attr = 0;
        int rc = dir_find_short(parent, short11, &lba, &off, &cluster, &size,
                                &attr);
        if (rc == -2) {
            return 0;
        }
        if (rc < 0 && rc != -2) {
            return rc;
        }
    }
    return -28;
}

static int write_lfn_entries(unsigned long *lba, unsigned int *off,
                             const char *name, int count,
                             unsigned char checksum) {
    int len = 0;
    while (name[len]) {
        len++;
    }
    for (int ordinal = count; ordinal >= 1; ordinal--) {
        unsigned char entry[32];
        for (int i = 0; i < 32; i++) {
            entry[i] = 0;
        }
        entry[0] = (unsigned char)(ordinal | (ordinal == count ? 0x40 : 0));
        entry[11] = FAT32_ATTR_LFN;
        entry[13] = checksum;
        unsigned short units[13];
        for (int i = 0; i < 13; i++) {
            int pos = (ordinal - 1) * 13 + i;
            if (pos < len) {
                units[i] = (unsigned char)name[pos];
            } else if (pos == len) {
                units[i] = 0;
            } else {
                units[i] = 0xFFFF;
            }
        }
        for (int i = 0; i < 5; i++) {
            unsigned short u = units[i];
            entry[1 + i * 2] = (unsigned char)(u & 0xFF);
            entry[2 + i * 2] = (unsigned char)(u >> 8);
        }
        for (int i = 0; i < 6; i++) {
            unsigned short u = units[5 + i];
            entry[14 + i * 2] = (unsigned char)(u & 0xFF);
            entry[15 + i * 2] = (unsigned char)(u >> 8);
        }
        for (int i = 0; i < 2; i++) {
            unsigned short u = units[11 + i];
            entry[28 + i * 2] = (unsigned char)(u & 0xFF);
            entry[29 + i * 2] = (unsigned char)(u >> 8);
        }
        int rc = write_entry_bytes(*lba, *off, entry);
        if (rc < 0) {
            return rc;
        }
        entry_advance(lba, off);
    }
    return 0;
}

static int dir_iter(int handle, unsigned long index, char *name, int *type,
                    unsigned int *size, unsigned int *cluster_out,
                    unsigned long *entry_lba, unsigned int *entry_off);

static int create_node(int parent, const char *name, unsigned int attr,
                       int *handle_out) {
    if (parent < 0 || parent >= FAT32_HANDLES || !g_handles[parent].used) {
        return -22;
    }
    if ((g_handles[parent].attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }
    unsigned char short11[11];
    int needs_lfn = make_short_name(name, short11) != 0;
    int rc;
    if (needs_lfn) {
        rc = choose_short_name(parent, name, short11);
        if (rc < 0) {
            return rc;
        }
    }

    for (unsigned long i = 0;; i++) {
        char existing[OA_FAT32_NAME_MAX + 1];
        int type = 0;
        unsigned int size = 0;
        unsigned int cluster = 0;
        unsigned long lba = 0;
        unsigned int off = 0;
        rc = dir_iter(parent, i, existing, &type, &size, &cluster, &lba, &off);
        if (rc < 0) {
            return rc;
        }
        if (rc == 0) {
            break;
        }
        if (name_equal(existing, name)) {
            return -17;
        }
    }

    int name_len = 0;
    while (name[name_len]) {
        name_len++;
    }
    int lfn_count = needs_lfn ? (name_len + 12) / 13 : 0;
    unsigned long entry_lba = 0;
    unsigned int entry_off = 0;
    rc = find_free_run(parent, (unsigned int)(lfn_count + 1), &entry_lba,
                       &entry_off);
    if (rc < 0) {
        return rc;
    }

    unsigned int cluster = 0;
    rc = fat_alloc_cluster(&cluster);
    if (rc < 0) {
        return rc;
    }
    rc = zero_cluster(cluster);
    if (rc < 0) {
        fat_free_chain(cluster);
        return rc;
    }

    unsigned char entry[32];
    for (int i = 0; i < 32; i++) {
        entry[i] = 0;
    }
    for (int i = 0; i < 11; i++) {
        entry[i] = short11[i];
    }
    entry[11] = (unsigned char)attr;
    put_cluster(entry, cluster);

    unsigned long short_lba = entry_lba;
    unsigned int short_off = entry_off;
    if (lfn_count > 0) {
        rc = write_lfn_entries(&short_lba, &short_off, name, lfn_count,
                               (unsigned char)short_checksum(short11));
        if (rc < 0) {
            fat_free_chain(cluster);
            return rc;
        }
    }
    rc = write_entry_bytes(short_lba, short_off, entry);
    if (rc < 0) {
        fat_free_chain(cluster);
        return rc;
    }

    if (attr & FAT32_ATTR_DIR) {
        unsigned long lba = g_data_start +
                            (unsigned long)(cluster - 2) *
                                (g_cluster_size / FAT32_SECTOR_SIZE);
        unsigned char dir[FAT32_SECTOR_SIZE];
        for (int i = 0; i < FAT32_SECTOR_SIZE; i++) {
            dir[i] = 0;
        }
        for (int i = 0; i < 11; i++) {
            dir[i] = ' ';
        }
        dir[0] = '.';
        dir[11] = FAT32_ATTR_DIR;
        put_cluster(dir, cluster);
        for (int i = 0; i < 11; i++) {
            dir[32 + i] = ' ';
        }
        dir[32] = '.';
        dir[33] = '.';
        dir[32 + 11] = FAT32_ATTR_DIR;
        put_cluster(dir + 32, g_handles[parent].first_cluster);
        if (fat_sector_store(lba, dir) != 0) {
            fat_free_chain(cluster);
            return -5;
        }
    }

    int handle = handle_for(cluster, 0, attr, short_lba, short_off);
    if (handle < 0) {
        return handle;
    }
    *handle_out = handle;
    return 0;
}

int fat32_lookup_parent(const char *path, int *parent, char *name,
                        unsigned long len) {
    if (!g_ready || !path || path[0] != '/' || !parent || !name || len == 0) {
        return -22;
    }
    unsigned long path_len = 0;
    while (path[path_len]) {
        path_len++;
    }
    int slash = -1;
    for (unsigned long i = 0; i < path_len; i++) {
        if (path[i] == '/') {
            slash = (int)i;
        }
    }
    if (slash < 0 || (unsigned long)slash + 1 >= path_len) {
        return -22;
    }
    const char *leaf = path + slash + 1;
    unsigned long leaf_len = path_len - (unsigned long)slash - 1;
    if (leaf_len + 1 > len) {
        return -36;
    }
    memcpy(name, leaf, leaf_len);
    name[leaf_len] = 0;

    char parent_path[64];
    if (slash == 0) {
        parent_path[0] = '/';
        parent_path[1] = 0;
    } else {
        if ((unsigned long)slash >= sizeof(parent_path)) {
            return -36;
        }
        memcpy(parent_path, path, (unsigned long)slash);
        parent_path[slash] = 0;
    }
    int handle = fat32_lookup(parent_path);
    if (handle < 0) {
        return handle;
    }
    if ((g_handles[handle].attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }
    *parent = handle;
    return 0;
}

int fat32_create_file(int parent, const char *name) {
    int handle = -1;
    int rc = create_node(parent, name, 0x20, &handle);
    return rc < 0 ? rc : handle;
}

int fat32_mkdir(int parent, const char *name) {
    int handle = -1;
    int rc = create_node(parent, name, FAT32_ATTR_DIR, &handle);
    return rc < 0 ? rc : handle;
}

long fat32_write(int handle, unsigned long offset, const void *buf,
                 unsigned long len) {
    if (!g_ready || (!buf && len)) {
        return -22;
    }
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    fat32_handle_t *file = &g_handles[handle];
    if (file->attr & FAT32_ATTR_DIR) {
        return -21;
    }
    if (len == 0) {
        return 0;
    }
    if (offset + len < offset) {
        return -22;
    }
    unsigned long end = offset + len;
    unsigned int needed = (unsigned int)((end + g_cluster_size - 1) /
                                         g_cluster_size);
    unsigned int cluster = file->first_cluster;
    unsigned int count = 0;
    unsigned int last = 0;
    unsigned int guard = 0;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
        count++;
        last = cluster;
        cluster = fat_next(cluster);
    }
    if (needed > 0 && file->first_cluster == 0) {
        int rc = fat_alloc_cluster(&file->first_cluster);
        if (rc < 0) {
            return rc;
        }
        count = 1;
        last = file->first_cluster;
        rc = update_entry(file);
        if (rc < 0) {
            return rc;
        }
    }
    while (count < needed) {
        unsigned int fresh = 0;
        int rc = fat_alloc_cluster(&fresh);
        if (rc < 0) {
            return rc;
        }
        rc = fat_set(last, fresh);
        if (rc < 0) {
            fat_free_chain(fresh);
            return rc;
        }
        last = fresh;
        count++;
    }

    unsigned char zero[FAT32_SECTOR_SIZE] = {0};
    unsigned long gap = offset > file->size ? offset : file->size;
    for (unsigned long pos = file->size; pos < offset;) {
        unsigned int index = (unsigned int)(pos / g_cluster_size);
        unsigned int off = (unsigned int)(pos % g_cluster_size);
        unsigned int cur = file->first_cluster;
        for (unsigned int i = 0; i < index; i++) {
            cur = fat_next(cur);
        }
        unsigned int sector = off / FAT32_SECTOR_SIZE;
        unsigned int within = off % FAT32_SECTOR_SIZE;
        unsigned int chunk = FAT32_SECTOR_SIZE - within;
        if (chunk > offset - pos) {
            chunk = offset - pos;
        }
        unsigned long lba = g_data_start +
                            (unsigned long)(cur - 2) *
                                (g_cluster_size / FAT32_SECTOR_SIZE) +
                            sector;
        if (within || chunk < FAT32_SECTOR_SIZE) {
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
            memcpy(g_sector + within, zero, chunk);
            if (fat_sector_store(lba, g_sector) != 0) {
                return -5;
            }
        } else if (fat_sector_store(lba, zero) != 0) {
            return -5;
        }
        pos += chunk;
    }
    (void)gap;

    unsigned long done = 0;
    unsigned int index = (unsigned int)(offset / g_cluster_size);
    unsigned int within = (unsigned int)(offset % g_cluster_size);
    unsigned int cur = file->first_cluster;
    for (unsigned int i = 0; i < index; i++) {
        cur = fat_next(cur);
    }
    while (done < len) {
        unsigned int sector = within / FAT32_SECTOR_SIZE;
        unsigned int part = within % FAT32_SECTOR_SIZE;
        unsigned int chunk = FAT32_SECTOR_SIZE - part;
        if (chunk > len - done) {
            chunk = len - done;
        }
        unsigned long lba = g_data_start +
                            (unsigned long)(cur - 2) *
                                (g_cluster_size / FAT32_SECTOR_SIZE) +
                            sector;
        if (part || chunk < FAT32_SECTOR_SIZE) {
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
        }
        memcpy(g_sector + part, (const unsigned char *)buf + done, chunk);
        if (fat_sector_store(lba, g_sector) != 0) {
            return -5;
        }
        done += chunk;
        within += chunk;
        if (within >= g_cluster_size && done < len) {
            cur = fat_next(cur);
            within = 0;
        }
    }

    if (end > file->size) {
        file->size = (unsigned int)end;
    }
    int rc = update_entry(file);
    if (rc < 0) {
        return rc;
    }
    return (long)len;
}

int fat32_truncate(int handle, unsigned long size) {
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    fat32_handle_t *file = &g_handles[handle];
    if (file->attr & FAT32_ATTR_DIR) {
        return -21;
    }
    if (size > file->size) {
        return -38;
    }
    if (size == 0) {
        if (file->first_cluster >= 2) {
            int rc = fat_free_chain(file->first_cluster);
            if (rc < 0) {
                return rc;
            }
        }
        file->first_cluster = 0;
    }
    file->read_cluster = 0;
    file->read_index = 0;
    file->size = (unsigned int)size;
    return update_entry(file);
}

static int delete_entry_with_lfn(unsigned long entry_lba, unsigned int entry_off) {
    if (fat_sector_load(entry_lba) != 0) {
        return -5;
    }
    unsigned char checksum = (unsigned char)short_checksum(g_sector + entry_off);
    g_sector[entry_off] = 0xE5;
    unsigned int off = entry_off;
    for (int guard = 0; guard < 20 && off >= 32; guard++) {
        off -= 32;
        unsigned char *entry = g_sector + off;
        if (entry[11] != FAT32_ATTR_LFN || entry[13] != checksum) {
            break;
        }
        entry[0] = 0xE5;
    }
    return fat_sector_store(entry_lba, g_sector);
}

int fat32_unlink(int parent, const char *name) {
    unsigned long entry_lba = 0;
    unsigned int entry_off = 0;
    unsigned int cluster = 0;
    unsigned int size = 0;
    unsigned int attr = 0;
    int rc = dir_find_name(parent, name, &entry_lba, &entry_off, &cluster,
                           &size, &attr);
    if (rc < 0) {
        return rc;
    }
    if (attr & FAT32_ATTR_DIR) {
        return -21;
    }
    if (cluster >= 2) {
        rc = fat_free_chain(cluster);
        if (rc < 0) {
            return rc;
        }
    }
    return delete_entry_with_lfn(entry_lba, entry_off);
}

int fat32_rmdir(int parent, const char *name) {
    unsigned long entry_lba = 0;
    unsigned int entry_off = 0;
    unsigned int cluster = 0;
    unsigned int size = 0;
    unsigned int attr = 0;
    int rc = dir_find_name(parent, name, &entry_lba, &entry_off, &cluster,
                           &size, &attr);
    if (rc < 0) {
        return rc;
    }
    if ((attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }

    unsigned int scan = cluster;
    unsigned int guard = 0;
    while (scan >= 2 && scan < g_total_clusters + 2 &&
           scan < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
        unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
        for (unsigned int sector = 0; sector < sectors; sector++) {
            unsigned long lba = g_data_start +
                                (unsigned long)(scan - 2) * sectors + sector;
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
            for (int e = 0; e < 16; e++) {
                unsigned char *entry = g_sector + e * 32;
                if (entry[0] == 0x00) {
                    continue;
                }
                if (entry[0] == 0xE5) {
                    continue;
                }
                if (entry[11] == FAT32_ATTR_LFN ||
                    (entry[11] & FAT32_ATTR_VOLUME)) {
                    continue;
                }
                if (entry[0] == '.' &&
                    (entry[1] == ' ' || entry[1] == '.')) {
                    continue;
                }
                return -39;
            }
        }
        scan = fat_next(scan);
    }
    if (cluster >= 2) {
        rc = fat_free_chain(cluster);
        if (rc < 0) {
            return rc;
        }
    }
    return delete_entry_with_lfn(entry_lba, entry_off);
}

static int dir_iter(int handle, unsigned long index, char *name, int *type,
                    unsigned int *size, unsigned int *cluster_out,
                    unsigned long *entry_lba, unsigned int *entry_off) {
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    fat32_handle_t *dir = &g_handles[handle];
    if ((dir->attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }

    unsigned long seen = 0;
    unsigned int cluster = dir->first_cluster;
    unsigned short lfn_units[260];
    int lfn_active = 0;
    int lfn_max = 0;
    int lfn_sum = 0;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END) {
        for (unsigned int sector = 0; sector < g_cluster_size / FAT32_SECTOR_SIZE;
             sector++) {
            unsigned long lba = g_data_start +
                                (unsigned long)(cluster - 2) *
                                    (g_cluster_size / FAT32_SECTOR_SIZE) +
                                sector;
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
            for (int e = 0; e < 16; e++) {
                unsigned char *entry = g_sector + e * 32;
                if (entry[0] == 0x00) {
                    return 0;
                }
                if (entry[0] == 0xE5) {
                    continue;
                }
                unsigned int attr = entry[11];
                if (attr == FAT32_ATTR_LFN) {
                    int ordinal = entry[0] & 0x3F;
                    if (entry[0] & 0x40) {
                        lfn_active = 1;
                        lfn_max = ordinal;
                        lfn_sum = entry[13];
                    }
                    if (lfn_active && ordinal > 0 && ordinal <= 20) {
                        int offset = (ordinal - 1) * 13;
                        for (int i = 0; i < 5; i++) {
                            lfn_units[offset + i] = (unsigned short)rd16(entry + 1 + i * 2);
                        }
                        for (int i = 0; i < 6; i++) {
                            lfn_units[offset + 5 + i] =
                                (unsigned short)rd16(entry + 14 + i * 2);
                        }
                        for (int i = 0; i < 2; i++) {
                            lfn_units[offset + 11 + i] =
                                (unsigned short)rd16(entry + 28 + i * 2);
                        }
                    }
                    continue;
                }
                if (attr & FAT32_ATTR_VOLUME) {
                    lfn_active = 0;
                    continue;
                }

                char base[9];
                char ext[4];
                for (int i = 0; i < 8; i++) {
                    base[i] = entry[i] == ' ' ? 0 : lower((char)entry[i]);
                }
                base[8] = 0;
                for (int i = 0; i < 3; i++) {
                    ext[i] = entry[8 + i] == ' ' ? 0 : lower((char)entry[8 + i]);
                }
                ext[3] = 0;
                if (base[0] == '.') {
                    continue;
                }

                char full[OA_FAT32_NAME_MAX + 1];
                int n = 0;
                for (int i = 0; i < 8 && base[i] && n < OA_FAT32_NAME_MAX; i++) {
                    full[n++] = base[i];
                }
                if (ext[0] && n < OA_FAT32_NAME_MAX) {
                    full[n++] = '.';
                    for (int i = 0; i < 3 && ext[i] && n < OA_FAT32_NAME_MAX; i++) {
                        full[n++] = ext[i];
                    }
                }
                full[n] = 0;
                if (lfn_active && lfn_max > 0 && lfn_max <= 20 &&
                    lfn_sum == short_checksum(entry)) {
                    char long_name[OA_FAT32_NAME_MAX + 1];
                    lfn_to_name(lfn_units, lfn_max * 13, long_name);
                    if (long_name[0]) {
                        copy_name(full, long_name);
                    }
                }
                lfn_active = 0;

                if (seen == index) {
                    copy_name(name, full);
                    *type = (attr & FAT32_ATTR_DIR) ? OA_FAT32_TYPE_DIR
                                                    : OA_FAT32_TYPE_FILE;
                    *size = rd32(entry + 28);
                    *cluster_out = ((unsigned int)rd16(entry + 20) << 16) |
                                   rd16(entry + 26);
                    if (entry_lba) {
                        *entry_lba = lba;
                    }
                    if (entry_off) {
                        *entry_off = (unsigned int)e * 32;
                    }
                    return 1;
                }
                seen++;
            }
        }
        cluster = fat_next(cluster);
    }
    return 0;
}

static int fat32_try_bpb(unsigned long lba, unsigned long *out) {
    if (fat_sector_load(lba) != 0) {
        return -5;
    }
    if (g_sector[510] != 0x55 || g_sector[511] != 0xAA) {
        return -22;
    }
    if (rd16(g_sector + 11) != FAT32_SECTOR_SIZE ||
        g_sector[82] != 'F' || g_sector[83] != 'A' || g_sector[84] != 'T' ||
        g_sector[85] != '3' || g_sector[86] != '2') {
        return -22;
    }
    *out = lba;
    return 0;
}

/* Locate the FAT32 boot sector.  Real SD cards put it in an MBR partition
 * (Raspberry Pi OS boot starts at LBA 8192) or occasionally at LBA 0 as a
 * superfloppy; QEMU test images keep the raw BPB at FAT32_BASE_LBA. */
static int fat32_find_bpb(unsigned long *out) {
    unsigned char mbr[FAT32_SECTOR_SIZE];
    unsigned long base = 0;
    if (block_read(g_dev, 0, 1, mbr) == 0 &&
        mbr[510] == 0x55 && mbr[511] == 0xAA) {
        if (fat32_try_bpb(0, &base) == 0) {
            *out = base;
            return 0;
        }
        for (int i = 0; i < 4; i++) {
            const unsigned char *entry = mbr + 446 + i * 16;
            unsigned int type = entry[4];
            unsigned long start = rd32(entry + 8);
            if (type == 0 || start == 0) {
                continue;
            }
            if (fat32_try_bpb(start, &base) == 0) {
                *out = base;
                return 0;
            }
        }
    }
    if (fat32_try_bpb(FAT32_BASE_LBA, &base) == 0) {
        *out = base;
        return 0;
    }
    return -22;
}

int fat32_mount(int dev) {
    if (dev < 0) {
        return -2;
    }
    g_dev = dev;
    if (g_ready) {
        return 0;
    }
    unsigned long base_lba = 0;
    if (fat32_find_bpb(&base_lba) != 0) {
        return -22;
    }
    unsigned int reserved = rd16(g_sector + 14);
    unsigned int num_fats = g_sector[16];
    unsigned int spc = g_sector[13];
    unsigned int fat_size = rd32(g_sector + 36);
    unsigned int total = rd32(g_sector + 32);
    if (reserved == 0 || num_fats == 0 || spc == 0 || fat_size == 0 ||
        total <= reserved + num_fats * fat_size) {
        return -22;
    }
    g_fat_start = base_lba + reserved;
    g_fat_size = fat_size;
    g_num_fats = num_fats;
    g_data_start = g_fat_start + num_fats * fat_size;
    g_cluster_size = FAT32_SECTOR_SIZE * spc;
    g_total_clusters = (total - (reserved + num_fats * fat_size)) / spc;
    g_root_cluster = rd32(g_sector + 44);
    if (g_root_cluster < 2 || g_root_cluster >= g_total_clusters + 2) {
        return -22;
    }
    g_root_handle = handle_for(g_root_cluster, 0, FAT32_ATTR_DIR, 0, 0);
    if (g_root_handle < 0) {
        return g_root_handle;
    }
    g_ready = 1;
    return 0;
}

int fat32_lookup(const char *path) {
    if (!g_ready || !path || path[0] != '/') {
        return -22;
    }
    if (path[1] == 0) {
        return g_root_handle;
    }

    int cur = g_root_handle;
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            return cur;
        }
        char comp[OA_FAT32_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= OA_FAT32_NAME_MAX) {
                return -36;
            }
            comp[n++] = *p++;
        }
        comp[n] = 0;

        int found = -1;
        int type = 0;
        unsigned int size = 0;
        unsigned int cluster = 0;
        unsigned long entry_lba = 0;
        unsigned int entry_off = 0;
        for (unsigned long i = 0;; i++) {
            char name[OA_FAT32_NAME_MAX + 1];
            int item_type = 0;
            unsigned int item_size = 0;
            unsigned int item_cluster = 0;
            int rc = dir_iter(cur, i, name, &item_type, &item_size, &item_cluster,
                              &entry_lba, &entry_off);
            if (rc <= 0) {
                break;
            }
            if (name_equal(name, comp)) {
                found = 1;
                type = item_type;
                size = item_size;
                cluster = item_cluster;
                break;
            }
        }
        if (found < 0) {
            return -2;
        }
        cur = handle_for(cluster, size,
                         type == OA_FAT32_TYPE_DIR ? FAT32_ATTR_DIR : 0x20,
                         entry_lba, entry_off);
        if (cur < 0) {
            return cur;
        }
    }
}

long fat32_read(int handle, unsigned long offset, void *buf, unsigned long len) {
    if (!g_ready || !buf) {
        return -22;
    }
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    fat32_handle_t *file = &g_handles[handle];
    if (file->attr & FAT32_ATTR_DIR) {
        return -21;
    }
    if (offset >= file->size || len == 0) {
        return 0;
    }
    unsigned long remaining = file->size - offset;
    if (len > remaining) {
        len = remaining;
    }

    unsigned long cluster_index = offset / g_cluster_size;
    unsigned int cluster = file->first_cluster;
    unsigned long start_index = 0;
    if (file->read_cluster >= 2 &&
        file->read_cluster < g_total_clusters + 2 &&
        file->read_cluster < FAT32_CLUSTER_END &&
        file->read_index <= cluster_index) {
        cluster = file->read_cluster;
        start_index = file->read_index;
    }
    for (unsigned long i = start_index; i < cluster_index; i++) {
        cluster = fat_next(cluster);
        if (cluster < 2 || cluster >= g_total_clusters + 2 ||
            cluster >= FAT32_CLUSTER_END) {
            return -5;
        }
    }
    file->read_cluster = cluster;
    file->read_index = cluster_index;
    unsigned long cluster_off = offset % g_cluster_size;
    unsigned long done = 0;
    while (done < len) {
        unsigned long sector_index = cluster_off / FAT32_SECTOR_SIZE;
        unsigned long within = cluster_off % FAT32_SECTOR_SIZE;
        unsigned long chunk = FAT32_SECTOR_SIZE - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        unsigned long lba = g_data_start +
                            (unsigned long)(cluster - 2) *
                                (g_cluster_size / FAT32_SECTOR_SIZE) +
                            sector_index;
        if (fat_sector_load(lba) != 0) {
            return -5;
        }
        memcpy((unsigned char *)buf + done, g_sector + within, chunk);
        done += chunk;
        cluster_off += chunk;
        if (cluster_off >= g_cluster_size && done < len) {
            cluster = fat_next(cluster);
            if (cluster < 2 || cluster >= g_total_clusters + 2 ||
                cluster >= FAT32_CLUSTER_END) {
                return -5;
            }
            cluster_off = 0;
            file->read_index++;
            file->read_cluster = cluster;
        }
    }
    return (long)done;
}

long fat32_readdir(int handle, unsigned long index, oa_fat32_dirent_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    char name[OA_FAT32_NAME_MAX + 1];
    int type = 0;
    unsigned int size = 0;
    unsigned int cluster = 0;
    int rc = dir_iter(handle, index, name, &type, &size, &cluster, 0, 0);
    if (rc <= 0) {
        return rc;
    }
    out->type = type;
    copy_name(out->name, name);
    return 1;
}

int fat32_stat(int handle, oa_fat32_stat_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    out->type = (g_handles[handle].attr & FAT32_ATTR_DIR) ? OA_FAT32_TYPE_DIR
                                                          : OA_FAT32_TYPE_FILE;
    out->size = g_handles[handle].size;
    return 0;
}
