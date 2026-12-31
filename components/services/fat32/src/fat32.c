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
#define FAT32_HANDLES 512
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
    unsigned int write_cluster;
    unsigned long write_index;
    int write_valid;
    unsigned int tail_cluster;
    unsigned int chain_count;
    int chain_valid;
    int entry_dirty;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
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
static unsigned char g_fat_cache[FAT32_SECTOR_SIZE] __attribute__((aligned(16)));
static unsigned long g_fat_cache_lba;
static int g_fat_cache_valid;
static int g_fat_cache_dirty;
static unsigned int g_alloc_hint = 2;
static int g_fat_no_runs;
static unsigned char g_zero_sector[4096] __attribute__((aligned(16)));
static unsigned char g_read_cache[32 * FAT32_SECTOR_SIZE] __attribute__((aligned(16)));
static unsigned long g_read_cache_lba;
static unsigned int g_read_cache_count;
static int g_read_cache_valid;
static unsigned long long g_device_sectors;

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);
static int fat_sector_load(unsigned long lba);

static unsigned int rd16(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void wr16(unsigned char *p, unsigned int value) {
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
}

#if defined(__GNUC__) || defined(__clang__)
extern long long oa_clock_ms_for(int clockid) __attribute__((weak));
#endif

#define FAT32_EPOCH_1980 315532800UL

static unsigned long fat_now_sec(void) {
    long long ms = 0;
#if defined(__GNUC__) || defined(__clang__)
    if (oa_clock_ms_for) {
        ms = oa_clock_ms_for(0);
    }
#endif
    if (ms <= 0) {
        return FAT32_EPOCH_1980;
    }
    unsigned long sec = (unsigned long)(ms / 1000);
    if (sec < FAT32_EPOCH_1980) {
        sec = FAT32_EPOCH_1980;
    }
    return sec;
}

static long long fat_days_from_civil(int y, unsigned int m, unsigned int d) {
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned int yoe = (unsigned int)(y - era * 400);
    unsigned int doy =
        (153U * (m > 2U ? m - 3U : m + 9U) + 2U) / 5U + d - 1U;
    unsigned int doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return (long long)era * 146097LL + (long long)doe - 719468LL;
}

static void fat_civil_from_days(long long z, int *y, unsigned int *m,
                                unsigned int *d) {
    z += 719468LL;
    long long era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned int doe = (unsigned int)(z - era * 146097LL);
    unsigned int yoe =
        (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int yy = (int)yoe + (int)era * 400;
    unsigned int doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned int mp = (5U * doy + 2U) / 153U;
    unsigned int dd = doy - (153U * mp + 2U) / 5U + 1U;
    unsigned int mm = mp < 10U ? mp + 3U : mp - 9U;
    yy += (mm <= 2);
    *y = yy;
    *m = mm;
    *d = dd;
}

static void fat_epoch_to_fields(unsigned long epoch, unsigned int *date_out,
                                unsigned int *time_out) {
    if (epoch < FAT32_EPOCH_1980) {
        epoch = FAT32_EPOCH_1980;
    }
    long long days = (long long)(epoch / 86400UL);
    unsigned int secs = (unsigned int)(epoch % 86400UL);
    int year = 1980;
    unsigned int month = 1;
    unsigned int day = 1;
    fat_civil_from_days(days, &year, &month, &day);
    if (year < 1980) {
        year = 1980;
    } else if (year > 2107) {
        year = 2107;
        month = 12;
        day = 31;
        secs = 86398U;
    }
    unsigned int hour = secs / 3600U;
    unsigned int minute = (secs % 3600U) / 60U;
    unsigned int second = secs % 60U;
    *date_out = ((unsigned int)(year - 1980) << 9) |
                ((month & 0xFU) << 5) | (day & 0x1FU);
    *time_out = ((hour & 0x1FU) << 11) | ((minute & 0x3FU) << 5) |
                (((second / 2U) & 0x1FU));
}

static unsigned long fat_fields_to_epoch(unsigned int date,
                                         unsigned int time) {
    if (date == 0) {
        return 0;
    }
    int year = 1980 + (int)((date >> 9) & 0x7FU);
    unsigned int month = (date >> 5) & 0xFU;
    unsigned int day = date & 0x1FU;
    unsigned int hour = (time >> 11) & 0x1FU;
    unsigned int minute = (time >> 5) & 0x3FU;
    unsigned int second = (time & 0x1FU) * 2U;
    if (month < 1U || month > 12U || day < 1U || day > 31U ||
        hour > 23U || minute > 59U || second > 58U) {
        return 0;
    }
    long long days = fat_days_from_civil(year, month, day);
    long long epoch = days * 86400LL + (long long)hour * 3600LL +
                      (long long)minute * 60LL + (long long)second;
    return epoch > 0 ? (unsigned long)epoch : 0;
}

static void fat_entry_set_times(unsigned char *entry, unsigned long epoch) {
    unsigned int date = 0;
    unsigned int time = 0;
    fat_epoch_to_fields(epoch, &date, &time);
    entry[13] = 0;
    wr16(entry + 14, time);
    wr16(entry + 16, date);
    wr16(entry + 18, date);
    wr16(entry + 22, time);
    wr16(entry + 24, date);
}

static void fat_entry_get_times(const unsigned char *entry,
                                unsigned long *atime, unsigned long *mtime,
                                unsigned long *ctime) {
    unsigned int wdate = rd16(entry + 24);
    unsigned int wtime = rd16(entry + 22);
    unsigned int adate = rd16(entry + 18);
    unsigned int ctime16 = rd16(entry + 14);
    unsigned int cdate = rd16(entry + 16);
    unsigned long m = fat_fields_to_epoch(wdate, wtime);
    unsigned long a = fat_fields_to_epoch(adate, 0);
    unsigned long c = fat_fields_to_epoch(cdate, ctime16);
    if (atime) {
        *atime = a;
    }
    if (mtime) {
        *mtime = m;
    }
    if (ctime) {
        *ctime = c;
    }
}

static int fat_entry_load_times(unsigned long lba, unsigned int off,
                                unsigned long *atime, unsigned long *mtime,
                                unsigned long *ctime) {
    if (lba == 0) {
        if (atime) {
            *atime = 0;
        }
        if (mtime) {
            *mtime = 0;
        }
        if (ctime) {
            *ctime = 0;
        }
        return 0;
    }
    if (fat_sector_load(lba) != 0 || off + 32U > FAT32_SECTOR_SIZE) {
        return -5;
    }
    fat_entry_get_times(g_sector + off, atime, mtime, ctime);
    return 0;
}

/* Single-sector metadata cache and a file-data read cache.  File data is
 * read in physically-contiguous cluster runs so 512-byte clusters are not
 * expanded into 4 KiB read-ahead windows. */
static int fat_sector_load(unsigned long lba) {
    if (g_sector_valid && g_sector_lba == lba) {
        return 0;
    }
    int brc = block_read(g_dev, lba, 1, g_sector);
    if (brc != 0) {
        g_sector_valid = 0;
        return brc < 0 ? brc : -5;
    }
    g_sector_lba = lba;
    g_sector_valid = 1;
    return 0;
}

static int fat_sector_store(unsigned long lba, const unsigned char *data) {
    g_sector_valid = 0;
    if (g_read_cache_valid && lba >= g_read_cache_lba &&
        lba < g_read_cache_lba + g_read_cache_count) {
        g_read_cache_valid = 0;
    }
    int brc = block_write(g_dev, lba, 1, data);
    if (brc != 0) {
        g_read_cache_valid = 0;
        return brc < 0 ? brc : -5;
    }
    return 0;
}

/* Dirty FAT-sector cache: sequential cluster allocation and chain updates
 * touch many adjacent FAT entries.  Keep one sector in memory and write both
 * FAT copies only when moving to another sector or syncing the file. */
static int fat_cache_flush(void) {
    if (!g_fat_cache_valid || !g_fat_cache_dirty) {
        return 0;
    }
    for (unsigned int copy = 0; copy < g_num_fats; copy++) {
        unsigned long lba =
            g_fat_cache_lba + (unsigned long)copy * g_fat_size;
        int brc = block_write(g_dev, lba, 1, g_fat_cache);
        if (brc != 0) {
            return brc < 0 ? brc : -5;
        }
    }
    g_fat_cache_dirty = 0;
    return 0;
}

static int fat_cache_load(unsigned long lba) {
    if (g_fat_cache_valid && g_fat_cache_lba == lba) {
        return 0;
    }
    int frc = fat_cache_flush();
    if (frc != 0) {
        g_fat_cache_valid = 0;
        return frc < 0 ? frc : -5;
    }
    int brc = block_read(g_dev, lba, 1, g_fat_cache);
    if (brc != 0) {
        g_fat_cache_valid = 0;
        return brc < 0 ? brc : -5;
    }
    g_fat_cache_lba = lba;
    g_fat_cache_valid = 1;
    g_fat_cache_dirty = 0;
    return 0;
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
        if (!g_handles[i].used) {
            continue;
        }
        int same_entry = entry_lba != 0 &&
                         g_handles[i].entry_lba == entry_lba &&
                         g_handles[i].entry_off == entry_off;
        int same_file = g_handles[i].first_cluster == cluster &&
                        g_handles[i].size == size &&
                        g_handles[i].attr == attr;
        if (same_entry || same_file) {
            if (!g_handles[i].entry_dirty) {
                g_handles[i].first_cluster = cluster;
                g_handles[i].size = size;
                g_handles[i].attr = attr;
            }
            g_handles[i].entry_lba = entry_lba;
            g_handles[i].entry_off = entry_off;
            g_handles[i].read_cluster = 0;
            g_handles[i].read_index = 0;
            g_handles[i].write_cluster = 0;
            g_handles[i].write_index = 0;
            g_handles[i].write_valid = 0;
            g_handles[i].tail_cluster = 0;
            g_handles[i].chain_count = 0;
            g_handles[i].chain_valid = 0;
            if (!g_handles[i].entry_dirty) {
                (void)fat_entry_load_times(entry_lba, entry_off,
                                           &g_handles[i].atime,
                                           &g_handles[i].mtime,
                                           &g_handles[i].ctime);
            }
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
            g_handles[i].read_cluster = 0;
            g_handles[i].read_index = 0;
            g_handles[i].write_cluster = 0;
            g_handles[i].write_index = 0;
            g_handles[i].write_valid = 0;
            g_handles[i].tail_cluster = 0;
            g_handles[i].chain_count = 0;
            g_handles[i].chain_valid = 0;
            g_handles[i].entry_dirty = 0;
            g_handles[i].atime = 0;
            g_handles[i].mtime = 0;
            g_handles[i].ctime = 0;
            (void)fat_entry_load_times(entry_lba, entry_off,
                                       &g_handles[i].atime,
                                       &g_handles[i].mtime,
                                       &g_handles[i].ctime);
            return i;
        }
    }
    return -24;
}

static unsigned int fat_next(unsigned int cluster) {
    unsigned long offset = (unsigned long)cluster * 4UL;
    unsigned long lba = g_fat_start + offset / FAT32_SECTOR_SIZE;
    unsigned long within = offset % FAT32_SECTOR_SIZE;
    if (fat_cache_load(lba) != 0) {
        return 0;
    }
    return rd32(g_fat_cache + within) & 0x0FFFFFFFU;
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
    unsigned long lba = g_fat_start + offset / FAT32_SECTOR_SIZE;
    unsigned long within = offset % FAT32_SECTOR_SIZE;
    int crc = fat_cache_load(lba);
    if (crc != 0) {
        return crc < 0 ? crc : -5;
    }
    wr32(g_fat_cache + within, value & 0x0FFFFFFFU);
    g_fat_cache_dirty = 1;
    return 0;
}

static int fat_scan_range(unsigned int start, unsigned int end,
                          unsigned int *out) {
    if (start < 2) {
        start = 2;
    }
    if (end > g_total_clusters + 2) {
        end = g_total_clusters + 2;
    }
    g_read_cache_valid = 0;
    unsigned int cluster = start;
    while (cluster < end) {
        unsigned long offset = (unsigned long)cluster * 4UL;
        unsigned long sec = offset / FAT32_SECTOR_SIZE;
        unsigned long within = offset % FAT32_SECTOR_SIZE;
        if (sec >= g_fat_size) {
            return 0;
        }
        unsigned int chunk = 8;
        if (sec + chunk > g_fat_size) {
            chunk = (unsigned int)(g_fat_size - sec);
        }
        int brc = chunk ? block_read(g_dev, g_fat_start + sec, chunk,
                                     g_read_cache)
                        : -5;
        if (brc != 0) {
            g_read_cache_valid = 0;
            return brc < 0 ? brc : -5;
        }
        unsigned long bytes = (unsigned long)chunk * FAT32_SECTOR_SIZE;
        if (within >= bytes) {
            return 0;
        }
        unsigned int count = (unsigned int)((bytes - within) / 4UL);
        if (count == 0) {
            return 0;
        }
        if (cluster + count > end) {
            count = end - cluster;
        }
        for (unsigned int i = 0; i < count; i++) {
            if ((rd32(g_read_cache + within + (unsigned long)i * 4UL) &
                 0x0FFFFFFFU) == 0) {
                unsigned long found_off = within + (unsigned long)i * 4UL;
                unsigned long found_sec = found_off / FAT32_SECTOR_SIZE;
                memcpy(g_fat_cache,
                       g_read_cache + found_sec * FAT32_SECTOR_SIZE,
                       FAT32_SECTOR_SIZE);
                g_fat_cache_lba = g_fat_start + sec + found_sec;
                g_fat_cache_valid = 1;
                g_fat_cache_dirty = 0;
                g_read_cache_valid = 0;
                *out = cluster + i;
                return 1;
            }
        }
        cluster += count;
    }
    g_read_cache_valid = 0;
    return 0;
}

static int fat_alloc_cluster(unsigned int *out) {
    unsigned int total = g_total_clusters;
    if (total == 0) {
        return -28;
    }
    unsigned int limit = total + 2;
    unsigned int start = g_alloc_hint;
    if (start < 2 || start >= limit) {
        start = 2;
    }
    if (g_fat_cache_valid) {
        unsigned int scan = start;
        unsigned long off = (unsigned long)scan * 4UL;
        unsigned long lba = g_fat_start + off / FAT32_SECTOR_SIZE;
        if (lba == g_fat_cache_lba) {
            unsigned long within = off % FAT32_SECTOR_SIZE;
            while (scan < limit && within + 4UL <= FAT32_SECTOR_SIZE) {
                if ((rd32(g_fat_cache + within) & 0x0FFFFFFFU) == 0) {
                    int src = fat_set(scan, 0x0FFFFFFFU);
                    if (src != 0) {
                        return src < 0 ? src : -5;
                    }
                    *out = scan;
                    g_alloc_hint = scan + 1;
                    if (g_alloc_hint >= limit) {
                        g_alloc_hint = 2;
                    }
                    return 0;
                }
                scan++;
                within += 4UL;
            }
            start = scan < limit ? scan : 2;
        }
    }
    int frc = fat_cache_flush();
    if (frc != 0) {
        g_fat_cache_valid = 0;
        return frc < 0 ? frc : -5;
    }
    unsigned int cluster = 0;
    int found = fat_scan_range(start, limit, &cluster);
    if (found == 0 && start > 2) {
        found = fat_scan_range(2, start, &cluster);
    }
    if (found < 0) {
        return found;
    }
    if (found == 0) {
        return -28;
    }
    int src = fat_set(cluster, 0x0FFFFFFFU);
    if (src != 0) {
        return src < 0 ? src : -5;
    }
    *out = cluster;
    g_alloc_hint = cluster + 1;
    if (g_alloc_hint >= limit) {
        g_alloc_hint = 2;
    }
    return 0;
}

static int fat_contig_free_at(unsigned int start, unsigned int count) {
    unsigned int limit = g_total_clusters + 2;
    if (start < 2 || start >= limit) {
        return 0;
    }
    unsigned int run = 0;
    while (run < count && start + run < limit) {
        if (fat_next(start + run) != 0) {
            break;
        }
        run++;
    }
    return (int)run;
}

static int fat_alloc_run_at(unsigned int start, unsigned int count) {
    unsigned int limit = g_total_clusters + 2;
    for (unsigned int i = 0; i < count; i++) {
        unsigned int value = (i + 1 == count) ? 0x0FFFFFFFU : start + i + 1;
        if (fat_set(start + i, value) != 0) {
            return -5;
        }
    }
    g_alloc_hint = start + count;
    if (g_alloc_hint >= limit) {
        g_alloc_hint = 2;
    }
    return 0;
}

static int fat_scan_free_run_range(unsigned int start, unsigned int end,
                                   unsigned int count,
                                   unsigned int *out_first) {
    if (start < 2) {
        start = 2;
    }
    if (end > g_total_clusters + 2) {
        end = g_total_clusters + 2;
    }
    unsigned int run_start = 0;
    unsigned int run_len = 0;
    unsigned int cluster = start;
    while (cluster < end) {
        unsigned long offset = (unsigned long)cluster * 4UL;
        unsigned long sec = offset / FAT32_SECTOR_SIZE;
        unsigned long within = offset % FAT32_SECTOR_SIZE;
        if (sec >= g_fat_size) {
            break;
        }
        unsigned int chunk = 8;
        if (sec + chunk > g_fat_size) {
            chunk = (unsigned int)(g_fat_size - sec);
        }
        int brc = chunk ? block_read(g_dev, g_fat_start + sec, chunk,
                                     g_read_cache)
                        : -5;
        if (brc != 0) {
            g_read_cache_valid = 0;
            return brc < 0 ? brc : -5;
        }
        unsigned long bytes = (unsigned long)chunk * FAT32_SECTOR_SIZE;
        if (within >= bytes) {
            break;
        }
        unsigned int entries = (unsigned int)((bytes - within) / 4UL);
        if (entries == 0) {
            break;
        }
        if (cluster + entries > end) {
            entries = end - cluster;
        }
        for (unsigned int i = 0; i < entries; i++) {
            unsigned int value =
                rd32(g_read_cache + within + (unsigned long)i * 4UL) &
                0x0FFFFFFFU;
            if (value == 0) {
                if (run_len == 0) {
                    run_start = cluster + i;
                }
                run_len++;
                if (run_len >= count) {
                    g_read_cache_valid = 0;
                    *out_first = run_start;
                    return 0;
                }
            } else {
                run_len = 0;
            }
        }
        cluster += entries;
    }
    g_read_cache_valid = 0;
    return 1;
}

static int fat_find_run_once(unsigned int start, unsigned int count,
                             unsigned int *out_first) {
    unsigned int limit = g_total_clusters + 2;
    int rc = fat_scan_free_run_range(start, limit, count, out_first);
    if (rc < 0) {
        return rc;
    }
    if (rc == 0) {
        return 0;
    }
    if (start > 2) {
        rc = fat_scan_free_run_range(2, start, count, out_first);
        if (rc < 0) {
            return rc;
        }
        if (rc == 0) {
            return 0;
        }
    }
    return -28;
}

static int fat_find_free_run(unsigned int count, unsigned int *out_first) {
    unsigned int total = g_total_clusters;
    unsigned int limit = total + 2;
    if (total == 0 || count == 0 || count > total) {
        return -28;
    }
    int frc = fat_cache_flush();
    if (frc != 0) {
        g_fat_cache_valid = 0;
        return frc < 0 ? frc : -5;
    }
    unsigned int start = g_alloc_hint;
    if (start < 2 || start >= limit) {
        start = 2;
    }
    unsigned int prefer = count;
    if (prefer < 128) {
        prefer = 128;
    }
    if (prefer <= total) {
        int rc = fat_find_run_once(start, prefer, out_first);
        if (rc == 0) {
            return 0;
        }
        if (rc < 0) {
            return rc;
        }
    }
    return fat_find_run_once(start, count, out_first);
}

static int fat_free_chain(unsigned int first) {
    g_fat_no_runs = 0;
    g_read_cache_valid = 0;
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
    return fat_cache_flush();
}

static int zero_cluster(unsigned int cluster) {
    unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
    unsigned long lba = g_data_start +
                        (unsigned long)(cluster - 2) * sectors;
    g_sector_valid = 0;
    g_read_cache_valid = 0;
    while (sectors > 0) {
        unsigned int chunk = sectors > 8 ? 8 : sectors;
        int brc = block_write(g_dev, lba, chunk, g_zero_sector);
        if (brc != 0) {
            return brc < 0 ? brc : -5;
        }
        lba += chunk;
        sectors -= chunk;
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
    if (parent < 0 || parent >= FAT32_HANDLES || !g_handles[parent].used) {
        return -22;
    }
    fat32_handle_t *dir = &g_handles[parent];
    if ((dir->attr & FAT32_ATTR_DIR) == 0) {
        return -20;
    }
    unsigned int cluster = dir->first_cluster;
    unsigned short lfn_units[260];
    int lfn_active = 0;
    int lfn_max = 0;
    int lfn_sum = 0;
    unsigned int sectors = g_cluster_size / FAT32_SECTOR_SIZE;
    while (cluster >= 2 && cluster < g_total_clusters + 2 &&
           cluster < FAT32_CLUSTER_END) {
        for (unsigned int sector = 0; sector < sectors; sector++) {
            unsigned long lba = g_data_start +
                                (unsigned long)(cluster - 2) * sectors +
                                sector;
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
                            lfn_units[offset + i] =
                                (unsigned short)rd16(entry + 1 + i * 2);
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
                    lfn_active = 0;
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
                if (!name_equal(full, name)) {
                    continue;
                }
                if (entry_lba) {
                    *entry_lba = lba;
                }
                if (entry_off) {
                    *entry_off = (unsigned int)e * 32;
                }
                *cluster_out = ((unsigned int)rd16(entry + 20) << 16) |
                               rd16(entry + 26);
                *size_out = rd32(entry + 28);
                *attr_out = (attr & FAT32_ATTR_DIR) ? FAT32_ATTR_DIR : 0x20;
                return 0;
            }
        }
        cluster = fat_next(cluster);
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

static void fat_handle_touch(fat32_handle_t *handle) {
    if (!handle) {
        return;
    }
    unsigned long now = fat_now_sec();
    handle->atime = now;
    handle->mtime = now;
    handle->entry_dirty = 1;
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
    if (handle->mtime != 0) {
        unsigned int date = 0;
        unsigned int time = 0;
        fat_epoch_to_fields(handle->mtime, &date, &time);
        wr16(entry + 22, time);
        wr16(entry + 24, date);
    }
    if (handle->atime != 0) {
        unsigned int date = 0;
        unsigned int time = 0;
        fat_epoch_to_fields(handle->atime, &date, &time);
        wr16(entry + 18, date);
    }
    return fat_sector_store(handle->entry_lba, g_sector);
}

int fat32_sync(int handle) {
    if (!g_ready) {
        return -22;
    }
    if (handle < 0 || handle >= FAT32_HANDLES || !g_handles[handle].used) {
        return -22;
    }
    fat32_handle_t *file = &g_handles[handle];
    int rc = fat_cache_flush();
    if (rc < 0) {
        return rc;
    }
    if (file->entry_dirty) {
        rc = update_entry(file);
        if (rc < 0) {
            return rc;
        }
        file->entry_dirty = 0;
    }
    return 0;
}

int fat32_info(unsigned int out[8]) {
    if (!g_ready || !out) {
        return -22;
    }
    out[0] = g_cluster_size;
    out[1] = g_total_clusters;
    out[2] = g_alloc_hint;
    out[3] = g_fat_size;
    out[4] = g_num_fats;
    unsigned int free_count = 0;
    unsigned int max_run = 0;
    unsigned int run = 0;
    unsigned int runs8 = 0;
    unsigned int cluster = 2;
    unsigned int limit = g_total_clusters + 2;
    g_read_cache_valid = 0;
    while (cluster < limit) {
        unsigned long offset = (unsigned long)cluster * 4UL;
        unsigned long sec = offset / FAT32_SECTOR_SIZE;
        unsigned long within = offset % FAT32_SECTOR_SIZE;
        if (sec >= g_fat_size) {
            break;
        }
        unsigned int chunk = 8;
        if (sec + chunk > g_fat_size) {
            chunk = (unsigned int)(g_fat_size - sec);
        }
        if (chunk == 0 ||
            block_read(g_dev, g_fat_start + sec, chunk, g_read_cache) != 0) {
            return -5;
        }
        unsigned long bytes = (unsigned long)chunk * FAT32_SECTOR_SIZE;
        if (within >= bytes) {
            break;
        }
        unsigned int entries = (unsigned int)((bytes - within) / 4UL);
        if (entries == 0) {
            break;
        }
        if (cluster + entries > limit) {
            entries = limit - cluster;
        }
        for (unsigned int i = 0; i < entries; i++) {
            unsigned int value =
                rd32(g_read_cache + within + (unsigned long)i * 4UL) &
                0x0FFFFFFFU;
            if (value == 0) {
                free_count++;
                run++;
                if (run > max_run) {
                    max_run = run;
                }
                if (run == 8) {
                    runs8++;
                }
            } else {
                run = 0;
            }
        }
        cluster += entries;
    }
    g_read_cache_valid = 0;
    out[5] = free_count;
    out[6] = max_run;
    out[7] = runs8;
    return 0;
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

/* Create a directory entry that reuses an existing cluster chain (rename). */
static int create_entry_with_cluster(int parent, const char *name,
                                     unsigned int attr, unsigned int cluster,
                                     unsigned int size,
                                     const unsigned char *times,
                                     unsigned long *out_lba,
                                     unsigned int *out_off) {
    if (!g_ready || parent < 0 || parent >= FAT32_HANDLES ||
        !g_handles[parent].used || !name || !name[0]) {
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
    unsigned long existing_lba = 0;
    unsigned int existing_off = 0;
    unsigned int existing_cluster = 0;
    unsigned int existing_size = 0;
    unsigned int existing_attr = 0;
    rc = dir_find_name(parent, name, &existing_lba, &existing_off,
                       &existing_cluster, &existing_size, &existing_attr);
    if (rc == 0) {
        return -17;
    }
    if (rc != -2) {
        return rc;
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
    unsigned char entry[32];
    for (int i = 0; i < 32; i++) {
        entry[i] = 0;
    }
    for (int i = 0; i < 11; i++) {
        entry[i] = short11[i];
    }
    entry[11] = (unsigned char)attr;
    put_cluster(entry, cluster);
    wr32(entry + 28, size);
    if (times) {
        memcpy(entry + 13, times, 13);
    } else {
        fat_entry_set_times(entry, fat_now_sec());
    }
    unsigned long short_lba = entry_lba;
    unsigned int short_off = entry_off;
    if (lfn_count > 0) {
        rc = write_lfn_entries(&short_lba, &short_off, name, lfn_count,
                               (unsigned char)short_checksum(short11));
        if (rc < 0) {
            return rc;
        }
    }
    rc = write_entry_bytes(short_lba, short_off, entry);
    if (rc < 0) {
        return rc;
    }
    if (out_lba) {
        *out_lba = short_lba;
    }
    if (out_off) {
        *out_off = short_off;
    }
    return 0;
}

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

    {
        unsigned long existing_lba = 0;
        unsigned int existing_off = 0;
        unsigned int existing_cluster = 0;
        unsigned int existing_size = 0;
        unsigned int existing_attr = 0;
        rc = dir_find_name(parent, name, &existing_lba, &existing_off,
                           &existing_cluster, &existing_size, &existing_attr);
        if (rc == 0) {
            return -17;
        }
        if (rc != -2) {
            return rc;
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
    if (attr & FAT32_ATTR_DIR) {
        rc = zero_cluster(cluster);
        if (rc < 0) {
            fat_free_chain(cluster);
            return rc;
        }
    }

    unsigned long now = fat_now_sec();
    unsigned char entry[32];
    for (int i = 0; i < 32; i++) {
        entry[i] = 0;
    }
    for (int i = 0; i < 11; i++) {
        entry[i] = short11[i];
    }
    entry[11] = (unsigned char)attr;
    put_cluster(entry, cluster);
    fat_entry_set_times(entry, now);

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
        fat_entry_set_times(dir, now);
        for (int i = 0; i < 11; i++) {
            dir[32 + i] = ' ';
        }
        dir[32] = '.';
        dir[33] = '.';
        dir[32 + 11] = FAT32_ATTR_DIR;
        put_cluster(dir + 32, g_handles[parent].first_cluster);
        fat_entry_set_times(dir + 32, now);
        if (fat_sector_store(lba, dir) != 0) {
            fat_free_chain(cluster);
            return -5;
        }
    }

    int handle = handle_for(cluster, 0, attr, short_lba, short_off);
    if (handle < 0) {
        return handle;
    }
    rc = fat_cache_flush();
    if (rc < 0) {
        return rc;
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

    if (file->first_cluster < 2 && needed > 0) {
        int rc = fat_alloc_cluster(&file->first_cluster);
        if (rc < 0) {
            return rc;
        }
        file->chain_count = 1;
        file->tail_cluster = file->first_cluster;
        file->chain_valid = 1;
        file->write_valid = 0;
        file->entry_dirty = 1;
    }
    if (file->first_cluster >= 2 && !file->chain_valid) {
        unsigned int cluster = file->first_cluster;
        unsigned int count = 0;
        unsigned int tail = 0;
        unsigned int guard = 0;
        while (cluster >= 2 && cluster < g_total_clusters + 2 &&
               cluster < FAT32_CLUSTER_END && guard++ < g_total_clusters) {
            count++;
            tail = cluster;
            cluster = fat_next(cluster);
        }
        if (count == 0) {
            return -5;
        }
        file->chain_count = count;
        file->tail_cluster = tail;
        file->chain_valid = 1;
    }
    if (needed > 0 && file->chain_count == 0) {
        return -5;
    }
    while (file->chain_count < needed) {
        unsigned int want = needed - file->chain_count;
        unsigned int fresh = 0;
        unsigned int got = 0;
        if (want > 1) {
            unsigned int hint = g_alloc_hint;
            if (hint < 2 || hint >= g_total_clusters + 2) {
                hint = 2;
            }
            int avail = fat_contig_free_at(hint, want);
            if ((unsigned int)avail == want) {
                if (fat_alloc_run_at(hint, want) != 0) {
                    return -5;
                }
                fresh = hint;
                got = want;
            } else if (!g_fat_no_runs) {
                int found = fat_find_free_run(want, &fresh);
                if (found == 0) {
                    if (fat_alloc_run_at(fresh, want) != 0) {
                        return -5;
                    }
                    got = want;
                } else if (found < 0) {
                    return -5;
                } else {
                    g_fat_no_runs = 1;
                }
            }
            if (got == 0 && g_fat_no_runs) {
                avail = fat_contig_free_at(hint, want);
                if (avail > 1) {
                    if (fat_alloc_run_at(hint, (unsigned int)avail) != 0) {
                        return -5;
                    }
                    fresh = hint;
                    got = (unsigned int)avail;
                }
            }
        }
        if (got == 0) {
            int rc = fat_alloc_cluster(&fresh);
            if (rc < 0) {
                return rc;
            }
            got = 1;
        }
        int rc = fat_set(file->tail_cluster, fresh);
        if (rc < 0) {
            fat_free_chain(fresh);
            return rc;
        }
        file->tail_cluster = fresh + got - 1;
        file->chain_count += got;
        file->entry_dirty = 1;
    }

    unsigned int old_size = file->size;

    /* Fill a seek-created hole with zeroes (rare path). */
    unsigned char zero[FAT32_SECTOR_SIZE] = {0};
    if (offset > old_size) {
        for (unsigned long pos = old_size; pos < offset;) {
            unsigned int index = (unsigned int)(pos / g_cluster_size);
            unsigned int off = (unsigned int)(pos % g_cluster_size);
            unsigned int cur = file->first_cluster;
            for (unsigned int i = 0; i < index; i++) {
                cur = fat_next(cur);
                if (cur < 2 || cur >= g_total_clusters + 2 ||
                    cur >= FAT32_CLUSTER_END) {
                    return -5;
                }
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
    }

    unsigned int index = (unsigned int)(offset / g_cluster_size);
    unsigned int within = (unsigned int)(offset % g_cluster_size);
    unsigned int cur = 0;
    unsigned int cur_index = 0;
    if (file->write_valid && file->write_cluster >= 2 &&
        file->write_index <= index) {
        cur = file->write_cluster;
        cur_index = (unsigned int)file->write_index;
    } else {
        cur = file->first_cluster;
        cur_index = 0;
    }
    while (cur_index < index) {
        cur = fat_next(cur);
        if (cur < 2 || cur >= g_total_clusters + 2 ||
            cur >= FAT32_CLUSTER_END) {
            return -5;
        }
        cur_index++;
    }

    unsigned int sectors_per_cluster = g_cluster_size / FAT32_SECTOR_SIZE;
    unsigned long done = 0;
    unsigned int final_cur = cur;
    unsigned int final_index = cur_index;
    while (done < len) {
        unsigned int sector = within / FAT32_SECTOR_SIZE;
        unsigned int part = within % FAT32_SECTOR_SIZE;
        unsigned long lba = g_data_start +
                            (unsigned long)(cur - 2) * sectors_per_cluster +
                            sector;
        const unsigned char *src = (const unsigned char *)buf + done;
        unsigned long avail = len - done;
        if (part == 0) {
            unsigned int max_sec = sectors_per_cluster - sector;
            unsigned int avail_sec = (unsigned int)(avail / FAT32_SECTOR_SIZE);
            if (max_sec < avail_sec) {
                unsigned int probe = cur;
                while (max_sec < avail_sec) {
                    unsigned int next = fat_next(probe);
                    if (next < 2 || next >= g_total_clusters + 2 ||
                        next >= FAT32_CLUSTER_END || next != probe + 1) {
                        break;
                    }
                    max_sec += sectors_per_cluster;
                    probe = next;
                }
            }
            unsigned int nsec = avail_sec;
            if (nsec > max_sec) {
                nsec = max_sec;
            }
            if (nsec > 0) {
                int brc = block_write(g_dev, lba, nsec, src);
                if (brc != 0) {
                    g_read_cache_valid = 0;
                    return brc < 0 ? brc : -5;
                }
                g_sector_valid = 0;
                if (g_read_cache_valid &&
                    !(lba + nsec <= g_read_cache_lba ||
                      lba >= g_read_cache_lba + g_read_cache_count)) {
                    g_read_cache_valid = 0;
                }
                unsigned long bytes = (unsigned long)nsec * FAT32_SECTOR_SIZE;
                done += bytes;
                unsigned long total_off = within + bytes;
                unsigned int adv = (unsigned int)(total_off /
                                                  g_cluster_size);
                within = (unsigned int)(total_off % g_cluster_size);
                if (done < len) {
                    for (unsigned int i = 0; i < adv; i++) {
                        cur = fat_next(cur);
                        if (cur < 2 || cur >= g_total_clusters + 2 ||
                            cur >= FAT32_CLUSTER_END) {
                            return -5;
                        }
                        cur_index++;
                    }
                } else {
                    unsigned long last_rel = total_off - 1;
                    unsigned int adv_last =
                        (unsigned int)(last_rel / g_cluster_size);
                    for (unsigned int i = 0; i < adv_last; i++) {
                        cur = fat_next(cur);
                        if (cur < 2 || cur >= g_total_clusters + 2 ||
                            cur >= FAT32_CLUSTER_END) {
                            return -5;
                        }
                        cur_index++;
                    }
                    final_cur = cur;
                    final_index = cur_index;
                }
                continue;
            }
        }
        unsigned int chunk = FAT32_SECTOR_SIZE - part;
        if (chunk > avail) {
            chunk = (unsigned int)avail;
        }
        if (part || chunk < FAT32_SECTOR_SIZE) {
            if (fat_sector_load(lba) != 0) {
                return -5;
            }
        }
        memcpy(g_sector + part, src, chunk);
        if (fat_sector_store(lba, g_sector) != 0) {
            return -5;
        }
        done += chunk;
        unsigned long total_off = within + chunk;
        unsigned int adv = (unsigned int)(total_off / g_cluster_size);
        within = (unsigned int)(total_off % g_cluster_size);
        if (done < len) {
            for (unsigned int i = 0; i < adv; i++) {
                cur = fat_next(cur);
                if (cur < 2 || cur >= g_total_clusters + 2 ||
                    cur >= FAT32_CLUSTER_END) {
                    return -5;
                }
                cur_index++;
            }
        } else {
            unsigned long last_rel = total_off - 1;
            unsigned int adv_last =
                (unsigned int)(last_rel / g_cluster_size);
            for (unsigned int i = 0; i < adv_last; i++) {
                cur = fat_next(cur);
                if (cur < 2 || cur >= g_total_clusters + 2 ||
                    cur >= FAT32_CLUSTER_END) {
                    return -5;
                }
                cur_index++;
            }
            final_cur = cur;
            final_index = cur_index;
        }
    }
    if (end > file->size) {
        file->size = (unsigned int)end;
        file->entry_dirty = 1;
    }
    file->write_cluster = final_cur;
    file->write_index = final_index;
    file->write_valid = 1;
    fat_handle_touch(file);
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
    file->write_cluster = 0;
    file->write_index = 0;
    file->write_valid = 0;
    file->tail_cluster = 0;
    file->chain_count = 0;
    file->chain_valid = 0;
    file->size = (unsigned int)size;
    fat_handle_touch(file);
    g_read_cache_valid = 0;
    return fat32_sync(handle);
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

static void rename_update_handles(unsigned long old_lba, unsigned int old_off,
                                  int keep_old, unsigned long new_lba,
                                  unsigned int new_off, unsigned int new_cluster,
                                  unsigned int new_size, unsigned int new_attr,
                                  unsigned long replaced_lba,
                                  unsigned int replaced_off,
                                  unsigned int replaced_cluster,
                                  unsigned int replaced_size,
                                  unsigned int replaced_attr) {
    for (int i = 0; i < FAT32_HANDLES; i++) {
        fat32_handle_t *h = &g_handles[i];
        if (!h->used) {
            continue;
        }
        if (h->entry_lba == old_lba && h->entry_off == old_off) {
            if (!keep_old) {
                memset(h, 0, sizeof(*h));
                continue;
            }
            h->entry_lba = new_lba;
            h->entry_off = new_off;
            h->first_cluster = new_cluster;
            h->size = new_size;
            h->attr = new_attr;
            h->entry_dirty = 0;
            h->read_cluster = 0;
            h->read_index = 0;
            h->write_cluster = 0;
            h->write_index = 0;
            h->write_valid = 0;
            h->tail_cluster = 0;
            h->chain_count = 0;
            h->chain_valid = 0;
        } else if (replaced_lba != 0 && h->entry_lba == replaced_lba &&
                   h->entry_off == replaced_off) {
            h->first_cluster = replaced_cluster;
            h->size = replaced_size;
            h->attr = replaced_attr;
            h->entry_dirty = 0;
            h->read_cluster = 0;
            h->read_index = 0;
            h->write_cluster = 0;
            h->write_index = 0;
            h->write_valid = 0;
            h->tail_cluster = 0;
            h->chain_count = 0;
            h->chain_valid = 0;
        }
    }
}

int fat32_rename(int old_parent, const char *old_name, int new_parent,
                 const char *new_name) {
    if (!g_ready || !old_name || !new_name || !old_name[0] || !new_name[0]) {
        return -22;
    }
    if (old_parent < 0 || old_parent >= FAT32_HANDLES ||
        !g_handles[old_parent].used ||
        (g_handles[old_parent].attr & FAT32_ATTR_DIR) == 0) {
        return -22;
    }
    if (new_parent < 0 || new_parent >= FAT32_HANDLES ||
        !g_handles[new_parent].used ||
        (g_handles[new_parent].attr & FAT32_ATTR_DIR) == 0) {
        return -22;
    }
    unsigned long old_lba = 0;
    unsigned int old_off = 0;
    unsigned int old_cluster = 0;
    unsigned int old_size = 0;
    unsigned int old_attr = 0;
    int rc = dir_find_name(old_parent, old_name, &old_lba, &old_off,
                           &old_cluster, &old_size, &old_attr);
    if (rc < 0) {
        return rc;
    }
    if (old_attr & FAT32_ATTR_DIR) {
        return -21;
    }
    unsigned char old_times[13];
    if (fat_sector_load(old_lba) != 0 ||
        old_off + 32U > FAT32_SECTOR_SIZE) {
        return -5;
    }
    memcpy(old_times, g_sector + old_off + 13, 13);
    unsigned long new_lba = 0;
    unsigned int new_off = 0;
    unsigned int new_cluster = 0;
    unsigned int new_size = 0;
    unsigned int new_attr = 0;
    rc = dir_find_name(new_parent, new_name, &new_lba, &new_off, &new_cluster,
                       &new_size, &new_attr);
    int replace = (rc == 0);
    if (rc < 0 && rc != -2) {
        return rc;
    }
    if (replace) {
        if (old_lba == new_lba && old_off == new_off) {
            return 0;
        }
        if (new_attr & FAT32_ATTR_DIR) {
            return -21;
        }
    }
    if (fat_cache_flush() != 0) {
        return -5;
    }
    if (!replace) {
        unsigned long created_lba = 0;
        unsigned int created_off = 0;
        rc = create_entry_with_cluster(new_parent, new_name, old_attr,
                                       old_cluster, old_size, old_times,
                                       &created_lba, &created_off);
        if (rc < 0) {
            return rc;
        }
        rc = delete_entry_with_lfn(old_lba, old_off);
        if (rc < 0) {
            return rc;
        }
        rename_update_handles(old_lba, old_off, 1, created_lba, created_off,
                              old_cluster, old_size, old_attr, 0, 0, 0, 0,
                              0);
        return 0;
    }
    unsigned int replaced_cluster = new_cluster;
    unsigned int replaced_size = new_size;
    if (fat_sector_load(new_lba) != 0) {
        return -5;
    }
    unsigned char *entry = g_sector + new_off;
    put_cluster(entry, old_cluster);
    wr32(entry + 28, old_size);
    entry[11] = (unsigned char)old_attr;
    memcpy(entry + 13, old_times, 13);
    if (fat_sector_store(new_lba, g_sector) != 0) {
        return -5;
    }
    rc = delete_entry_with_lfn(old_lba, old_off);
    if (rc < 0) {
        return rc;
    }
    if (replaced_cluster >= 2) {
        if (fat_free_chain(replaced_cluster) != 0) {
            return -5;
        }
    }
    rename_update_handles(old_lba, old_off, 0, 0, 0, 0, 0, 0, new_lba, new_off,
                          old_cluster, old_size, old_attr);
    return 0;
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
    unsigned int fsinfo = rd16(g_sector + 48);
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
    g_fat_cache_valid = 0;
    g_fat_cache_dirty = 0;
    g_fat_cache_lba = 0;
    g_sector_valid = 0;
    g_read_cache_valid = 0;
    g_read_cache_lba = 0;
    g_read_cache_count = 0;
    g_device_sectors = block_capacity(g_dev);
    g_alloc_hint = 2;
    g_fat_no_runs = 0;
    if (fsinfo > 0 && fsinfo < reserved) {
        unsigned char info[FAT32_SECTOR_SIZE];
        if (block_read(g_dev, base_lba + fsinfo, 1, info) == 0) {
            unsigned int lead = rd32(info + 0);
            unsigned int trail = rd32(info + 484);
            unsigned int next = rd32(info + 492);
            if (lead == 0x41615252u && trail == 0x61417272u &&
                next >= 2 && next < g_total_clusters + 2) {
                g_alloc_hint = next;
            }
        }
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

        unsigned int size = 0;
        unsigned int cluster = 0;
        unsigned long entry_lba = 0;
        unsigned int entry_off = 0;
        unsigned int attr = 0;
        int rc = dir_find_name(cur, comp, &entry_lba, &entry_off, &cluster,
                               &size, &attr);
        if (rc < 0) {
            return rc == -2 ? -2 : rc;
        }
        cur = handle_for(cluster, size, attr, entry_lba, entry_off);
        if (cur < 0) {
            return cur;
        }
    }
}

static int fat_cluster_run(unsigned int cluster, unsigned int sector_index,
                           unsigned int max_sectors, unsigned long *out_lba,
                           unsigned int *out_count) {
    unsigned int spc = g_cluster_size / FAT32_SECTOR_SIZE;
    if (spc == 0 || sector_index >= spc) {
        return -5;
    }
    unsigned long lba = g_data_start +
                        (unsigned long)(cluster - 2) * spc + sector_index;
    unsigned int run = spc - sector_index;
    if (run > max_sectors) {
        run = max_sectors;
    }
    unsigned int probe = cluster;
    while (run < max_sectors) {
        unsigned int next = fat_next(probe);
        if (next < 2 || next >= g_total_clusters + 2 ||
            next >= FAT32_CLUSTER_END || next != probe + 1) {
            break;
        }
        unsigned int add = spc;
        if (run + add > max_sectors) {
            add = max_sectors - run;
        }
        run += add;
        probe = next;
        if (add < spc) {
            break;
        }
    }
    *out_lba = lba;
    *out_count = run;
    return 0;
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
        unsigned int sector_index = (unsigned int)(cluster_off /
                                                   FAT32_SECTOR_SIZE);
        unsigned long within = cluster_off % FAT32_SECTOR_SIZE;
        unsigned long chunk = FAT32_SECTOR_SIZE - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        unsigned long lba = g_data_start +
                            (unsigned long)(cluster - 2) *
                                (g_cluster_size / FAT32_SECTOR_SIZE) +
                            sector_index;
        if (!(g_read_cache_valid && lba >= g_read_cache_lba &&
              lba < g_read_cache_lba + g_read_cache_count)) {
            unsigned long first_lba = 0;
            unsigned int count = 0;
            if (fat_cluster_run(cluster, sector_index, 32, &first_lba,
                                &count) != 0) {
                return -5;
            }
            if (block_read(g_dev, first_lba, count, g_read_cache) != 0) {
                g_read_cache_valid = 0;
                return -5;
            }
            g_read_cache_lba = first_lba;
            g_read_cache_count = count;
            g_read_cache_valid = 1;
        }
        memcpy((unsigned char *)buf + done,
               g_read_cache + (lba - g_read_cache_lba) * FAT32_SECTOR_SIZE +
                   within,
               chunk);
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
    out->atime = g_handles[handle].atime;
    out->mtime = g_handles[handle].mtime;
    out->ctime = g_handles[handle].ctime;
    return 0;
}
