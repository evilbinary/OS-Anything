/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "ext2.h"
#include "block.h"
#include "runtime.h"


static const oa_block_ops_t *g_ext2_block_ops;
static void *g_ext2_block_ctx;
static int g_ext2_block_ready;

static void ext2_block_runtime(void) {
    if (g_ext2_block_ready) {
        return;
    }
    g_ext2_block_ready = 1;
    oa_runtime_t *rt = runtime_default();
    if (!rt || !rt->ops || !rt->ops->get_cap) {
        return;
    }
    oa_iface_t cap;
    if (rt->ops->get_cap(rt, OA_CAP_BLOCK, 0, &cap) != OA_OK || !cap.ops) {
        return;
    }
    g_ext2_block_ops = (const oa_block_ops_t *)cap.ops;
    g_ext2_block_ctx = cap.ctx;
}

static int ext2_block_read(unsigned long long lba, unsigned int count,
                               unsigned char *buf) {
    ext2_block_runtime();
    if (g_ext2_block_ops && g_ext2_block_ops->read) {
        return g_ext2_block_ops->read(g_ext2_block_ctx, lba, buf, count);
    }
    return block_read(lba, count, buf);
}

static int ext2_block_write(unsigned long long lba, unsigned int count,
                                const unsigned char *buf) {
    ext2_block_runtime();
    if (g_ext2_block_ops && g_ext2_block_ops->write) {
        return g_ext2_block_ops->write(g_ext2_block_ctx, lba, buf, count);
    }
    return block_write(lba, count, buf);
}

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
static unsigned int g_block_bitmap_block;
static unsigned int g_inode_bitmap_block;
static unsigned int g_first_ino = 11;
static unsigned char g_super[1024];
static unsigned char g_sector[EXT2_SECTOR_SIZE] __attribute__((aligned(16)));
static unsigned char g_block[EXT2_MAX_BLOCK] __attribute__((aligned(16)));
static unsigned char g_block2[EXT2_MAX_BLOCK] __attribute__((aligned(16)));
static unsigned char g_bitmap[EXT2_MAX_BLOCK] __attribute__((aligned(16)));

int strcmp(const char *a, const char *b);
void *memset(void *s, int c, unsigned long n);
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
        if (ext2_block_read(lba + i, 1, out + i * EXT2_SECTOR_SIZE) != 0) {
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
    if (ext2_block_read(lba, 1, g_sector) != 0) {
        return -5;
    }
    memcpy(out, g_sector + within, sizeof(ext2_inode_t));
    return 0;
}

static int write_inode(int ino, const ext2_inode_t *inode) {
    if (ino < 1 || (unsigned int)ino > g_inodes_count) {
        return -22;
    }
    unsigned long offset = (unsigned long)(ino - 1) * g_inode_size;
    unsigned long lba = g_inode_table_lba + offset / EXT2_SECTOR_SIZE;
    unsigned long within = offset % EXT2_SECTOR_SIZE;
    if (ext2_block_read(lba, 1, g_sector) != 0) {
        return -5;
    }
    memcpy(g_sector + within, inode, sizeof(ext2_inode_t));
    return ext2_block_write(lba, 1, g_sector);
}

static int write_block(unsigned int block, const unsigned char *data) {
    if (block >= g_blocks_count) {
        return -22;
    }
    unsigned int sectors = g_block_size / EXT2_SECTOR_SIZE;
    unsigned long lba = EXT2_BASE_LBA + (unsigned long)block * sectors;
    for (unsigned int i = 0; i < sectors; i++) {
        if (ext2_block_write(lba + i, 1, data + i * EXT2_SECTOR_SIZE) != 0) {
            return -5;
        }
    }
    return 0;
}

static int bitmap_alloc(unsigned int bitmap_block, unsigned int start,
                        unsigned int count, unsigned int *out) {
    if (read_block(bitmap_block, g_bitmap) != 0) {
        return -5;
    }
    for (unsigned int bit = start; bit < start + count; bit++) {
        if ((g_bitmap[bit / 8] & (1U << (bit % 8))) == 0) {
            g_bitmap[bit / 8] |= (unsigned char)(1U << (bit % 8));
            if (write_block(bitmap_block, g_bitmap) != 0) {
                return -5;
            }
            *out = bit;
            return 0;
        }
    }
    return -28;
}

static int bitmap_free(unsigned int bitmap_block, unsigned int bit) {
    if (read_block(bitmap_block, g_bitmap) != 0) {
        return -5;
    }
    g_bitmap[bit / 8] &= (unsigned char)~(1U << (bit % 8));
    return write_block(bitmap_block, g_bitmap);
}

static int alloc_block(unsigned int *out) {
    return bitmap_alloc(g_block_bitmap_block, 0, g_blocks_count, out);
}

static int free_block(unsigned int block) {
    if (block == 0 || block >= g_blocks_count) {
        return -22;
    }
    return bitmap_free(g_block_bitmap_block, block);
}

static int alloc_inode(unsigned int *out) {
    if (g_first_ino < 1 || g_first_ino > g_inodes_count) {
        return -28;
    }
    unsigned int bit = 0;
    int rc = bitmap_alloc(g_inode_bitmap_block, g_first_ino - 1,
                          g_inodes_count - (g_first_ino - 1), &bit);
    if (rc < 0) {
        return rc;
    }
    *out = bit + 1;
    return 0;
}

static int free_inode(unsigned int ino) {
    if (ino < 1 || ino > g_inodes_count) {
        return -22;
    }
    return bitmap_free(g_inode_bitmap_block, ino - 1);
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

static int dir_add(int parent, const char *name, int ino, int type) {
    ext2_inode_t dir;
    int rc = read_inode(parent, &dir);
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
    unsigned int needed = (8 + name_len + 3) & ~3U;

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
            unsigned int rec_len = rd16(g_block + offset + 4);
            unsigned int entry_name_len = g_block[offset + 6];
            if (rec_len == 0) {
                break;
            }
            unsigned int actual = (8 + entry_name_len + 3) & ~3U;
            if (rec_len >= actual + needed) {
                g_block[offset + 4] = (unsigned char)(actual & 0xFF);
                g_block[offset + 5] = (unsigned char)(actual >> 8);
                unsigned int new_off = offset + actual;
                unsigned int new_rec = rec_len - actual;
                g_block[new_off + 0] = (unsigned char)(ino & 0xFF);
                g_block[new_off + 1] = (unsigned char)((ino >> 8) & 0xFF);
                g_block[new_off + 2] = (unsigned char)((ino >> 16) & 0xFF);
                g_block[new_off + 3] = (unsigned char)((ino >> 24) & 0xFF);
                g_block[new_off + 4] = (unsigned char)(new_rec & 0xFF);
                g_block[new_off + 5] = (unsigned char)(new_rec >> 8);
                g_block[new_off + 6] = (unsigned char)name_len;
                g_block[new_off + 7] = (unsigned char)type;
                for (unsigned int i = 0; i < name_len; i++) {
                    g_block[new_off + 8 + i] = (unsigned char)name[i];
                }
                return write_block(block, g_block);
            }
            offset += rec_len;
        }
    }

    for (int b = 0; b < 12; b++) {
        if (dir.block[b] != 0) {
            continue;
        }
        unsigned int block = 0;
        rc = alloc_block(&block);
        if (rc < 0) {
            return rc;
        }
        memset(g_block, 0, g_block_size);
        g_block[0] = (unsigned char)(ino & 0xFF);
        g_block[1] = (unsigned char)((ino >> 8) & 0xFF);
        g_block[2] = (unsigned char)((ino >> 16) & 0xFF);
        g_block[3] = (unsigned char)((ino >> 24) & 0xFF);
        g_block[4] = (unsigned char)(g_block_size & 0xFF);
        g_block[5] = (unsigned char)((g_block_size >> 8) & 0xFF);
        g_block[6] = (unsigned char)name_len;
        g_block[7] = (unsigned char)type;
        for (unsigned int i = 0; i < name_len; i++) {
            g_block[8 + i] = (unsigned char)name[i];
        }
        rc = write_block(block, g_block);
        if (rc < 0) {
            free_block(block);
            return rc;
        }
        dir.block[b] = block;
        dir.size += g_block_size;
        dir.blocks += g_block_size / EXT2_SECTOR_SIZE;
        rc = write_inode(parent, &dir);
        if (rc < 0) {
            free_block(block);
            dir.block[b] = 0;
            dir.size -= g_block_size;
            dir.blocks -= g_block_size / EXT2_SECTOR_SIZE;
            return rc;
        }
        return 0;
    }
    return -28;
}

static int dir_remove(int parent, const char *name) {
    ext2_inode_t dir;
    int rc = read_inode(parent, &dir);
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
            if (rec_len == 0) {
                break;
            }
            if (entry_ino != 0 && entry_name_len == name_len &&
                text_equal_n((const char *)g_block + offset + 8, name,
                             name_len)) {
                g_block[offset + 0] = 0;
                g_block[offset + 1] = 0;
                g_block[offset + 2] = 0;
                g_block[offset + 3] = 0;
                return write_block(block, g_block);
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
    if (ext2_block_read(super_lba, 1, g_super) != 0 ||
        ext2_block_read(super_lba + 1, 1, g_super + EXT2_SECTOR_SIZE) != 0) {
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
    if (ext2_block_read(gd_lba, 1, g_sector) != 0) {
        return -5;
    }
    g_block_bitmap_block = rd32(g_sector + 0);
    g_inode_bitmap_block = rd32(g_sector + 4);
    unsigned int inode_table = rd32(g_sector + 8);
    g_first_ino = rd32(g_super + 84);
    if (g_first_ino < 1 || g_first_ino > g_inodes_count) {
        g_first_ino = 11;
    }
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

static void put_dirent(unsigned char *buf, unsigned int offset, int ino,
                       const char *name, unsigned int name_len,
                       unsigned int type, unsigned int rec_len) {
    buf[offset + 0] = (unsigned char)(ino & 0xFF);
    buf[offset + 1] = (unsigned char)((ino >> 8) & 0xFF);
    buf[offset + 2] = (unsigned char)((ino >> 16) & 0xFF);
    buf[offset + 3] = (unsigned char)((ino >> 24) & 0xFF);
    buf[offset + 4] = (unsigned char)(rec_len & 0xFF);
    buf[offset + 5] = (unsigned char)((rec_len >> 8) & 0xFF);
    buf[offset + 6] = (unsigned char)name_len;
    buf[offset + 7] = (unsigned char)type;
    for (unsigned int i = 0; i < name_len; i++) {
        buf[offset + 8 + i] = (unsigned char)name[i];
    }
}

static int init_dir_block(unsigned int block, int self, int parent) {
    unsigned char *buf = g_block;
    for (unsigned int i = 0; i < g_block_size; i++) {
        buf[i] = 0;
    }
    put_dirent(buf, 0, self, ".", 1, 2, 12);
    put_dirent(buf, 12, parent, "..", 2, 2, 12);
    put_dirent(buf, 24, 0, "", 0, 0, g_block_size - 24);
    return write_block(block, buf);
}

static int release_blocks(ext2_inode_t *inode) {
    if (inode->block[14] != 0) {
        return -38;
    }
    for (int i = 0; i < 12; i++) {
        if (inode->block[i] != 0) {
            int rc = free_block(inode->block[i]);
            if (rc < 0) {
                return rc;
            }
        }
    }
    if (inode->block[12] != 0) {
        if (read_block(inode->block[12], g_block) != 0) {
            return -5;
        }
        unsigned int count = g_block_size / 4;
        for (unsigned int i = 0; i < count; i++) {
            unsigned int block = rd32(g_block + i * 4);
            if (block != 0) {
                int rc = free_block(block);
                if (rc < 0) {
                    return rc;
                }
            }
        }
        int rc = free_block(inode->block[12]);
        if (rc < 0) {
            return rc;
        }
    }
    if (inode->block[13] != 0) {
        if (read_block(inode->block[13], g_block) != 0) {
            return -5;
        }
        unsigned int count = g_block_size / 4;
        for (unsigned int i = 0; i < count; i++) {
            unsigned int outer = rd32(g_block + i * 4);
            if (outer == 0) {
                continue;
            }
            if (read_block(outer, g_block2) != 0) {
                return -5;
            }
            for (unsigned int j = 0; j < count; j++) {
                unsigned int block = rd32(g_block2 + j * 4);
                if (block != 0) {
                    int rc = free_block(block);
                    if (rc < 0) {
                        return rc;
                    }
                }
            }
            int rc = free_block(outer);
            if (rc < 0) {
                return rc;
            }
        }
        int rc = free_block(inode->block[13]);
        if (rc < 0) {
            return rc;
        }
    }
    for (int i = 0; i < 15; i++) {
        inode->block[i] = 0;
    }
    inode->blocks = 0;
    return 0;
}

static int create_node(int parent, const char *name, int type, int *ino_out) {
    ext2_inode_t dir;
    int rc = read_inode(parent, &dir);
    if (rc < 0) {
        return rc;
    }
    if (!is_dir(&dir) || !name || !name[0]) {
        return -22;
    }
    int existing = -1;
    int existing_type = 0;
    if (dir_find(parent, name, &existing, &existing_type) == 0) {
        return -17;
    }

    unsigned int ino = 0;
    rc = alloc_inode(&ino);
    if (rc < 0) {
        return rc;
    }
    unsigned int block = 0;
    rc = alloc_block(&block);
    if (rc < 0) {
        free_inode(ino);
        return rc;
    }
    if (type == OA_EXT2_TYPE_DIR) {
        rc = init_dir_block(block, (int)ino, parent);
    } else {
        memset(g_block, 0, g_block_size);
        rc = write_block(block, g_block);
    }
    if (rc < 0) {
        free_block(block);
        free_inode(ino);
        return rc;
    }

    ext2_inode_t node;
    unsigned char *raw = (unsigned char *)&node;
    for (unsigned int i = 0; i < sizeof(node); i++) {
        raw[i] = 0;
    }
    node.mode = (unsigned short)(type == OA_EXT2_TYPE_DIR ? 0x41ED : 0x81A4);
    node.size = type == OA_EXT2_TYPE_DIR ? g_block_size : 0;
    node.links = type == OA_EXT2_TYPE_DIR ? 2 : 1;
    node.blocks = g_block_size / EXT2_SECTOR_SIZE;
    node.block[0] = block;
    rc = write_inode((int)ino, &node);
    if (rc < 0) {
        free_block(block);
        free_inode(ino);
        return rc;
    }
    rc = dir_add(parent, name, (int)ino, type);
    if (rc < 0) {
        free_block(block);
        free_inode(ino);
        return rc;
    }
    *ino_out = (int)ino;
    return 0;
}

int ext2_lookup_parent(const char *path, int *parent, char *name,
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

    char parent_path[160];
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
    int ino = ext2_lookup(parent_path);
    if (ino < 0) {
        return ino;
    }
    *parent = ino;
    return 0;
}

static int ensure_block(ext2_inode_t *inode, unsigned int index,
                        unsigned int *out) {
    unsigned int per_block = g_block_size / 4;
    if (index < 12) {
        if (inode->block[index] == 0) {
            unsigned int block = 0;
            int rc = alloc_block(&block);
            if (rc < 0) {
                return rc;
            }
            memset(g_block, 0, g_block_size);
            rc = write_block(block, g_block);
            if (rc < 0) {
                free_block(block);
                return rc;
            }
            inode->block[index] = block;
        }
        *out = inode->block[index];
        return 0;
    }
    if (index < 12 + per_block) {
        if (inode->block[12] == 0) {
            unsigned int block = 0;
            int rc = alloc_block(&block);
            if (rc < 0) {
                return rc;
            }
            memset(g_block, 0, g_block_size);
            rc = write_block(block, g_block);
            if (rc < 0) {
                free_block(block);
                return rc;
            }
            inode->block[12] = block;
        }
        if (read_block(inode->block[12], g_block) != 0) {
            return -5;
        }
        unsigned int at = (index - 12) * 4;
        unsigned int block = rd32(g_block + at);
        if (block == 0) {
            int rc = alloc_block(&block);
            if (rc < 0) {
                return rc;
            }
            memset(g_block2, 0, g_block_size);
            rc = write_block(block, g_block2);
            if (rc < 0) {
                free_block(block);
                return rc;
            }
            g_block[at + 0] = (unsigned char)(block & 0xFF);
            g_block[at + 1] = (unsigned char)((block >> 8) & 0xFF);
            g_block[at + 2] = (unsigned char)((block >> 16) & 0xFF);
            g_block[at + 3] = (unsigned char)((block >> 24) & 0xFF);
            if (write_block(inode->block[12], g_block) != 0) {
                return -5;
            }
        }
        *out = block;
        return 0;
    }
    if (index >= 12 + per_block + per_block * per_block) {
        return -38;
    }
    unsigned int dindex = index - (12 + per_block);
    unsigned int outer = dindex / per_block;
    unsigned int inner = dindex % per_block;
    if (inode->block[13] == 0) {
        unsigned int block = 0;
        int rc = alloc_block(&block);
        if (rc < 0) {
            return rc;
        }
        memset(g_block, 0, g_block_size);
        rc = write_block(block, g_block);
        if (rc < 0) {
            free_block(block);
            return rc;
        }
        inode->block[13] = block;
    }
    if (read_block(inode->block[13], g_block) != 0) {
        return -5;
    }
    unsigned int outer_block = rd32(g_block + outer * 4);
    if (outer_block == 0) {
        int rc = alloc_block(&outer_block);
        if (rc < 0) {
            return rc;
        }
        memset(g_block2, 0, g_block_size);
        rc = write_block(outer_block, g_block2);
        if (rc < 0) {
            free_block(outer_block);
            return rc;
        }
        g_block[outer * 4 + 0] = (unsigned char)(outer_block & 0xFF);
        g_block[outer * 4 + 1] = (unsigned char)((outer_block >> 8) & 0xFF);
        g_block[outer * 4 + 2] = (unsigned char)((outer_block >> 16) & 0xFF);
        g_block[outer * 4 + 3] = (unsigned char)((outer_block >> 24) & 0xFF);
        if (write_block(inode->block[13], g_block) != 0) {
            return -5;
        }
    }
    if (read_block(outer_block, g_block2) != 0) {
        return -5;
    }
    unsigned int block = rd32(g_block2 + inner * 4);
    if (block == 0) {
        int rc = alloc_block(&block);
        if (rc < 0) {
            return rc;
        }
        g_block2[inner * 4 + 0] = (unsigned char)(block & 0xFF);
        g_block2[inner * 4 + 1] = (unsigned char)((block >> 8) & 0xFF);
        g_block2[inner * 4 + 2] = (unsigned char)((block >> 16) & 0xFF);
        g_block2[inner * 4 + 3] = (unsigned char)((block >> 24) & 0xFF);
        if (write_block(outer_block, g_block2) != 0) {
            return -5;
        }
        memset(g_block2, 0, g_block_size);
        rc = write_block(block, g_block2);
        if (rc < 0) {
            free_block(block);
            return rc;
        }
    }
    *out = block;
    return 0;
}

long ext2_write(int ino, unsigned long offset, const void *buf,
                unsigned long len) {
    if (!g_ready || (!buf && len)) {
        return -22;
    }
    if (len == 0) {
        return 0;
    }
    ext2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (!is_file(&node)) {
        return -21;
    }
    if (offset + len < offset) {
        return -22;
    }
    unsigned long end = offset + len;
    unsigned int needed = (unsigned int)((end + g_block_size - 1) /
                                         g_block_size);
    unsigned int per_block = g_block_size / 4;
    if (needed > 12 + per_block + per_block * per_block) {
        return -38;
    }
    for (unsigned int i = 0; i < needed; i++) {
        unsigned int block = 0;
        rc = ensure_block(&node, i, &block);
        if (rc < 0) {
            return rc;
        }
    }

    for (unsigned long pos = node.size; pos < offset;) {
        unsigned int index = (unsigned int)(pos / g_block_size);
        unsigned int block = 0;
        rc = ensure_block(&node, index, &block);
        if (rc < 0) {
            return rc;
        }
        unsigned int within = (unsigned int)(pos % g_block_size);
        unsigned int chunk = g_block_size - within;
        if (chunk > offset - pos) {
            chunk = offset - pos;
        }
        if (read_block(block, g_block) != 0) {
            return -5;
        }
        memset(g_block + within, 0, chunk);
        if (write_block(block, g_block) != 0) {
            return -5;
        }
        pos += chunk;
    }

    unsigned long done = 0;
    while (done < len) {
        unsigned long pos = offset + done;
        unsigned int index = (unsigned int)(pos / g_block_size);
        unsigned int block = 0;
        rc = ensure_block(&node, index, &block);
        if (rc < 0) {
            return rc;
        }
        unsigned int within = (unsigned int)(pos % g_block_size);
        unsigned int chunk = g_block_size - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        if (read_block(block, g_block) != 0) {
            return -5;
        }
        memcpy(g_block + within, (const unsigned char *)buf + done, chunk);
        if (write_block(block, g_block) != 0) {
            return -5;
        }
        done += chunk;
    }

    if (end > node.size) {
        node.size = (unsigned int)end;
    }
    unsigned int data_blocks = 0;
    for (int i = 0; i < 12; i++) {
        if (node.block[i] != 0) {
            data_blocks++;
        }
    }
    if (node.block[12] != 0) {
        unsigned int count = g_block_size / 4;
        if (read_block(node.block[12], g_block) != 0) {
            return -5;
        }
        for (unsigned int i = 0; i < count; i++) {
            if (rd32(g_block + i * 4) != 0) {
                data_blocks++;
            }
        }
        data_blocks++;
    }
    if (node.block[13] != 0) {
        unsigned int count = g_block_size / 4;
        if (read_block(node.block[13], g_block) != 0) {
            return -5;
        }
        for (unsigned int i = 0; i < count; i++) {
            unsigned int outer = rd32(g_block + i * 4);
            if (outer == 0) {
                continue;
            }
            data_blocks++;
            if (read_block(outer, g_block2) != 0) {
                return -5;
            }
            for (unsigned int j = 0; j < count; j++) {
                if (rd32(g_block2 + j * 4) != 0) {
                    data_blocks++;
                }
            }
        }
        data_blocks++;
    }
    node.blocks = data_blocks * (g_block_size / EXT2_SECTOR_SIZE);
    rc = write_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    return (long)len;
}

int ext2_truncate(int ino, unsigned long size) {
    ext2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (!is_file(&node)) {
        return -21;
    }
    if (size > node.size) {
        return -38;
    }
    if (size == 0) {
        rc = release_blocks(&node);
        if (rc < 0) {
            return rc;
        }
    }
    node.size = (unsigned int)size;
    return write_inode(ino, &node);
}

int ext2_create_file(int parent, const char *name) {
    int ino = -1;
    int rc = create_node(parent, name, OA_EXT2_TYPE_FILE, &ino);
    return rc < 0 ? rc : ino;
}

int ext2_mkdir(int parent, const char *name) {
    int ino = -1;
    int rc = create_node(parent, name, OA_EXT2_TYPE_DIR, &ino);
    return rc < 0 ? rc : ino;
}

int ext2_unlink(int parent, const char *name) {
    int ino = -1;
    int type = 0;
    int rc = dir_find(parent, name, &ino, &type);
    if (rc < 0) {
        return rc;
    }
    if (type != OA_EXT2_TYPE_FILE) {
        return -21;
    }
    ext2_inode_t node;
    rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    rc = release_blocks(&node);
    if (rc < 0) {
        return rc;
    }
    rc = write_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    rc = free_inode((unsigned int)ino);
    if (rc < 0) {
        return rc;
    }
    return dir_remove(parent, name);
}

int ext2_rmdir(int parent, const char *name) {
    int ino = -1;
    int type = 0;
    int rc = dir_find(parent, name, &ino, &type);
    if (rc < 0) {
        return rc;
    }
    if (type != OA_EXT2_TYPE_DIR) {
        return -20;
    }
    ext2_inode_t node;
    rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    for (int b = 0; b < 12; b++) {
        unsigned int block = node.block[b];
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
            if (rec_len == 0 || entry_ino == 0) {
                offset += rec_len ? rec_len : 8;
                continue;
            }
            const char *entry_name = (const char *)g_block + offset + 8;
            int dot = (name_len == 1 && entry_name[0] == '.') ||
                      (name_len == 2 && entry_name[0] == '.' &&
                       entry_name[1] == '.');
            if (!dot) {
                return -39;
            }
            offset += rec_len;
        }
    }
    rc = release_blocks(&node);
    if (rc < 0) {
        return rc;
    }
    rc = write_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    rc = free_inode((unsigned int)ino);
    if (rc < 0) {
        return rc;
    }
    return dir_remove(parent, name);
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
    unsigned int per_block = g_block_size / 4;
    while (done < len) {
        unsigned int block_index = (unsigned int)((offset + done) / g_block_size);
        unsigned int block;
        if (block_index < 12) {
            block = node.block[block_index];
        } else if (block_index < 12 + per_block) {
            if (node.block[12] == 0 ||
                read_block(node.block[12], g_block) != 0) {
                return -5;
            }
            block = rd32(g_block + (block_index - 12) * 4);
        } else if (block_index < 12 + per_block + per_block * per_block) {
            if (node.block[13] == 0 ||
                read_block(node.block[13], g_block) != 0) {
                return -5;
            }
            unsigned int dindex = block_index - (12 + per_block);
            unsigned int outer = rd32(g_block + (dindex / per_block) * 4);
            if (outer == 0 || read_block(outer, g_block2) != 0) {
                return -5;
            }
            block = rd32(g_block2 + (dindex % per_block) * 4);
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
