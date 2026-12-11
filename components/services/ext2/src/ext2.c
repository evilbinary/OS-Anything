/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "ext2.h"
#include "block.h"

#define EXT2_BASE_LBA 114688
#define EXT2_SECTOR_SIZE 512
#define EXT2_MAX_BLOCK 4096
#define EXT2_INODE_MIN 128

typedef struct {
    unsigned short mode;
    unsigned short uid;
    unsigned int size;
    unsigned int atime;
    unsigned int ctime;
    unsigned int mtime;
    unsigned int dtime;
    unsigned short gid;
    unsigned short links;
    unsigned int blocks;
    unsigned int flags;
    unsigned int osd1;
    unsigned int block[15];
    unsigned int generation;
    unsigned int file_acl;
    unsigned int dir_acl;
    unsigned int faddr;
    unsigned char osd2[12];
} ext2_inode_t;

static int g_ready;
static unsigned int g_inode_table_lba;
static unsigned int g_inode_size = EXT2_INODE_MIN;
static unsigned int g_inodes_count;
static unsigned int g_inodes_per_group;
static unsigned int g_blocks_count;
static unsigned int g_block_size;
static unsigned char g_super[1024];
static unsigned char g_sector[EXT2_SECTOR_SIZE] __attribute__((aligned(16)));
static unsigned char g_block[EXT2_MAX_BLOCK] __attribute__((aligned(16)));

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);

static unsigned int rd16(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int text_equal_n(const char *a, const char *b, unsigned int n) {
    for (unsigned int i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static void copy_name(char *dst, const char *src, unsigned int len) {
    unsigned int i = 0;
    while (i < len && i < OA_EXT2_NAME_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int read_block(unsigned int block, unsigned char *out) {
    if (block >= g_blocks_count) {
        return -22;
    }
    unsigned int sectors = g_block_size / EXT2_SECTOR_SIZE;
    unsigned long lba = EXT2_BASE_LBA + (unsigned long)block * sectors;
    for (unsigned int i = 0; i < sectors; i++) {
        if (block_read(lba + i, 1, out + i * EXT2_SECTOR_SIZE) != 0) {
            return -5;
        }
    }
    return 0;
}

static int read_inode(int ino, ext2_inode_t *out) {
    if (!g_ready || ino < 1 || (unsigned int)ino > g_inodes_count) {
        return -22;
    }
    unsigned long offset = (unsigned long)(ino - 1) * g_inode_size;
    unsigned long lba = g_inode_table_lba + offset / EXT2_SECTOR_SIZE;
    unsigned long within = offset % EXT2_SECTOR_SIZE;
    if (block_read(lba, 1, g_sector) != 0) {
        return -5;
    }
    memcpy(out, g_sector + within, sizeof(ext2_inode_t));
    return 0;
}

static int is_dir(const ext2_inode_t *inode) {
    return (inode->mode & 0xF000) == 0x4000;
}

static int is_file(const ext2_inode_t *inode) {
    return (inode->mode & 0xF000) == 0x8000;
}

static int dir_find(int ino, const char *name, int *child, int *child_type) {
    ext2_inode_t dir;
    int rc = read_inode(ino, &dir);
    if (rc < 0) {
        return rc;
    }
    if (!is_dir(&dir)) {
        return -20;
    }
    unsigned int name_len = 0;
    while (name[name_len]) {
        name_len++;
    }

    for (int b = 0; b < 12; b++) {
        unsigned int block = dir.block[b];
        if (block == 0) {
            break;
        }
        if (read_block(block, g_block) != 0) {
            return -5;
        }
        unsigned int offset = 0;
        while (offset + 8 <= g_block_size) {
            unsigned int entry_ino = rd32(g_block + offset);
            unsigned int rec_len = rd16(g_block + offset + 4);
            unsigned int entry_name_len = g_block[offset + 6];
            unsigned int entry_type = g_block[offset + 7];
            if (rec_len == 0) {
                break;
            }
            if (entry_ino != 0 && entry_name_len == name_len &&
                text_equal_n((const char *)g_block + offset + 8, name,
                             name_len)) {
                *child = (int)entry_ino;
                *child_type = (int)entry_type;
                return 0;
            }
            offset += rec_len;
        }
    }
    return -2;
}

int ext2_mount(void) {
    if (g_ready) {
        return 0;
    }
    if (block_init() != 0) {
        return -2;
    }
    unsigned long super_lba = (unsigned long)EXT2_BASE_LBA +
                             1024 / EXT2_SECTOR_SIZE;
    if (block_read(super_lba, 1, g_super) != 0 ||
        block_read(super_lba + 1, 1, g_super + EXT2_SECTOR_SIZE) != 0) {
        return -5;
    }
    if (rd16(g_super + 56) != 0xEF53) {
        return -22;
    }
    unsigned int log_block = rd32(g_super + 24);
    if (log_block > 2) {
        return -22;
    }
    g_block_size = 1024U << log_block;
    if (g_block_size < 1024 || g_block_size > EXT2_MAX_BLOCK) {
        return -22;
    }
    g_inodes_count = rd32(g_super + 0);
    g_blocks_count = rd32(g_super + 4);
    g_inodes_per_group = rd32(g_super + 40);
    if (g_inodes_count == 0 || g_blocks_count == 0 ||
        g_inodes_per_group == 0 || g_inodes_count > g_inodes_per_group) {
        return -22;
    }
    unsigned int rev = rd32(g_super + 76);
    unsigned int inode_size = rev == 0 ? EXT2_INODE_MIN : rd16(g_super + 88);
    if (inode_size < EXT2_INODE_MIN) {
        inode_size = EXT2_INODE_MIN;
    }
    g_inode_size = inode_size;

    unsigned int first_data_block = rd32(g_super + 20);
    unsigned int gd_block = first_data_block + 1;
    unsigned long gd_lba = EXT2_BASE_LBA +
                           (unsigned long)gd_block *
                               (g_block_size / EXT2_SECTOR_SIZE);
    if (block_read(gd_lba, 1, g_sector) != 0) {
        return -5;
    }
    unsigned int inode_table = rd32(g_sector + 8);
    g_inode_table_lba = EXT2_BASE_LBA +
                        inode_table * (g_block_size / EXT2_SECTOR_SIZE);
    g_ready = 1;
    return 0;
}

int ext2_lookup(const char *path) {
    if (!g_ready || !path || path[0] != '/') {
        return -22;
    }
    int cur = 2;
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            return cur;
        }
        char comp[OA_EXT2_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= OA_EXT2_NAME_MAX) {
                return -36;
            }
            comp[n++] = *p++;
        }
        comp[n] = 0;
        int child = -1;
        int type = 0;
        int rc = dir_find(cur, comp, &child, &type);
        if (rc < 0) {
            return rc;
        }
        cur = child;
    }
}

long ext2_read(int ino, unsigned long offset, void *buf, unsigned long len) {
    if (!g_ready || !buf) {
        return -22;
    }
    ext2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (!is_file(&node)) {
        return -21;
    }
    if (offset >= node.size || len == 0) {
        return 0;
    }
    unsigned long remaining = node.size - offset;
    if (len > remaining) {
        len = remaining;
    }

    unsigned long done = 0;
    while (done < len) {
        unsigned int block_index = (unsigned int)((offset + done) / g_block_size);
        unsigned int block;
        if (block_index < 12) {
            block = node.block[block_index];
        } else if (block_index < 12 + g_block_size / 4) {
            if (node.block[12] == 0 ||
                read_block(node.block[12], g_block) != 0) {
                return -5;
            }
            block = rd32(g_block + (block_index - 12) * 4);
        } else {
            return -38;
        }
        if (block == 0 || read_block(block, g_block) != 0) {
            return -5;
        }
        unsigned long within = (offset + done) % g_block_size;
        unsigned long chunk = g_block_size - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        memcpy((unsigned char *)buf + done, g_block + within, chunk);
        done += chunk;
    }
    return (long)done;
}

long ext2_readdir(int ino, unsigned long index, oa_ext2_dirent_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    ext2_inode_t dir;
    int rc = read_inode(ino, &dir);
    if (rc < 0) {
        return rc;
    }
    if (!is_dir(&dir)) {
        return -20;
    }

    unsigned long seen = 0;
    for (int b = 0; b < 12; b++) {
        unsigned int block = dir.block[b];
        if (block == 0) {
            break;
        }
        if (read_block(block, g_block) != 0) {
            return -5;
        }
        unsigned int offset = 0;
        while (offset + 8 <= g_block_size) {
            unsigned int entry_ino = rd32(g_block + offset);
            unsigned int rec_len = rd16(g_block + offset + 4);
            unsigned int name_len = g_block[offset + 6];
            unsigned int file_type = g_block[offset + 7];
            if (rec_len == 0) {
                break;
            }
            if (entry_ino != 0) {
                const char *name = (const char *)g_block + offset + 8;
                int skip = (name_len == 1 && name[0] == '.') ||
                           (name_len == 2 && name[0] == '.' && name[1] == '.');
                if (!skip) {
                    if (seen == index) {
                        out->type = file_type == 2 ? OA_EXT2_TYPE_DIR
                                                   : OA_EXT2_TYPE_FILE;
                        copy_name(out->name, name, name_len);
                        return 1;
                    }
                    seen++;
                }
            }
            offset += rec_len;
        }
    }
    return 0;
}

int ext2_stat(int ino, oa_ext2_stat_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    ext2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    out->type = is_dir(&node) ? OA_EXT2_TYPE_DIR
                              : (is_file(&node) ? OA_EXT2_TYPE_FILE : 0);
    out->size = node.size;
    return 0;
}
