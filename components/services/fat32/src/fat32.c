/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "fat32.h"
#include "block.h"

#define FAT32_BASE_LBA 16384
#define FAT32_SECTOR_SIZE 512
#define FAT32_HANDLES 32
#define FAT32_ATTR_DIR 0x10
#define FAT32_ATTR_VOLUME 0x08
#define FAT32_ATTR_LFN 0x0F
#define FAT32_CLUSTER_END 0x0FFFFFF8U

typedef struct {
    int used;
    unsigned int first_cluster;
    unsigned int size;
    unsigned int attr;
} fat32_handle_t;

static int g_ready;
static unsigned int g_fat_start;
static unsigned int g_data_start;
static unsigned int g_cluster_size;
static unsigned int g_total_clusters;
static unsigned int g_root_cluster;
static int g_root_handle;
static fat32_handle_t g_handles[FAT32_HANDLES];
static unsigned char g_sector[FAT32_SECTOR_SIZE] __attribute__((aligned(16)));

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);

static unsigned int rd16(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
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

static int handle_for(unsigned int cluster, unsigned int size, unsigned int attr) {
    for (int i = 0; i < FAT32_HANDLES; i++) {
        if (g_handles[i].used && g_handles[i].first_cluster == cluster &&
            g_handles[i].size == size && g_handles[i].attr == attr) {
            return i;
        }
    }
    for (int i = 0; i < FAT32_HANDLES; i++) {
        if (!g_handles[i].used) {
            g_handles[i].used = 1;
            g_handles[i].first_cluster = cluster;
            g_handles[i].size = size;
            g_handles[i].attr = attr;
            return i;
        }
    }
    return -24;
}

static unsigned int fat_next(unsigned int cluster) {
    unsigned long offset = (unsigned long)cluster * 4UL;
    unsigned long lba = g_fat_start + offset / FAT32_SECTOR_SIZE;
    unsigned long within = offset % FAT32_SECTOR_SIZE;
    if (block_read(lba, 1, g_sector) != 0) {
        return 0;
    }
    return rd32(g_sector + within) & 0x0FFFFFFFU;
}

static int dir_iter(int handle, unsigned long index, char *name, int *type,
                    unsigned int *size, unsigned int *cluster_out) {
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
            if (block_read(lba, 1, g_sector) != 0) {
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
                    return 1;
                }
                seen++;
            }
        }
        cluster = fat_next(cluster);
    }
    return 0;
}

int fat32_mount(void) {
    if (g_ready) {
        return 0;
    }
    if (block_init() != 0) {
        return -2;
    }
    if (block_read(FAT32_BASE_LBA, 1, g_sector) != 0) {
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
    unsigned int reserved = rd16(g_sector + 14);
    unsigned int num_fats = g_sector[16];
    unsigned int spc = g_sector[13];
    unsigned int fat_size = rd32(g_sector + 36);
    unsigned int total = rd32(g_sector + 32);
    if (reserved == 0 || num_fats == 0 || spc == 0 || fat_size == 0 ||
        total <= reserved + num_fats * fat_size) {
        return -22;
    }
    g_fat_start = FAT32_BASE_LBA + reserved;
    g_data_start = g_fat_start + num_fats * fat_size;
    g_cluster_size = FAT32_SECTOR_SIZE * spc;
    g_total_clusters = (total - (reserved + num_fats * fat_size)) / spc;
    g_root_cluster = rd32(g_sector + 44);
    if (g_root_cluster < 2 || g_root_cluster >= g_total_clusters + 2) {
        return -22;
    }
    g_root_handle = handle_for(g_root_cluster, 0, FAT32_ATTR_DIR);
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
        for (unsigned long i = 0;; i++) {
            char name[OA_FAT32_NAME_MAX + 1];
            int item_type = 0;
            unsigned int item_size = 0;
            unsigned int item_cluster = 0;
            int rc = dir_iter(cur, i, name, &item_type, &item_size, &item_cluster);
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
                         type == OA_FAT32_TYPE_DIR ? FAT32_ATTR_DIR : 0x20);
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

    unsigned int cluster = file->first_cluster;
    unsigned long cluster_index = offset / g_cluster_size;
    for (unsigned long i = 0; i < cluster_index; i++) {
        cluster = fat_next(cluster);
        if (cluster < 2 || cluster >= g_total_clusters + 2 ||
            cluster >= FAT32_CLUSTER_END) {
            return -5;
        }
    }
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
        if (block_read(lba, 1, g_sector) != 0) {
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
    int rc = dir_iter(handle, index, name, &type, &size, &cluster);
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
