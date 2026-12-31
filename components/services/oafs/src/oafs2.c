/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "oafs2.h"
#include "block.h"

#define OAFS2_MAGIC "OAFS2\0\0\0"
#define OAFS2_VERSION 3
#define OAFS2_SECTOR_SIZE 512
#define OAFS2_BASE_LBA 2048
#define OAFS2_INODE_SIZE 128
#define OAFS2_INODE_MAX 64
#define OAFS2_DIRENT_SIZE 64
#define OAFS2_DIRENTS_PER_BLOCK (OAFS2_SECTOR_SIZE / OAFS2_DIRENT_SIZE)
#define OAFS2_BITMAP_BLOCKS 8
#define OAFS2_BITMAP_BYTES (OAFS2_BITMAP_BLOCKS * OAFS2_SECTOR_SIZE)

typedef struct {
    char magic[8];
    unsigned int version;
    unsigned int block_size;
    unsigned int inode_count;
    unsigned int inode_table_lba;
    unsigned int inode_table_blocks;
    unsigned int bitmap_lba;
    unsigned int bitmap_blocks;
    unsigned int data_start_lba;
    unsigned int root_inode;
    unsigned char reserved[468];
} oafs2_super_t;

typedef struct {
    unsigned int used;
    unsigned int type;
    unsigned int parent;
    unsigned int first_block;
    unsigned int blocks;
    unsigned int size;
    unsigned int atime;
    unsigned int mtime;
    unsigned int ctime;
    unsigned int reserved[23];
} oafs2_inode_t;

typedef struct {
    char name[48];
    unsigned int inode;
    unsigned int type;
    unsigned int reserved;
    unsigned int reserved2;
} oafs2_dirent_t;

static int g_ready;
static int g_dev;
static oafs2_super_t g_super;
static oafs2_inode_t g_inodes[OAFS2_INODE_MAX];
static unsigned char g_bitmap[OAFS2_BITMAP_BYTES];
static unsigned char g_sector[OAFS2_SECTOR_SIZE] __attribute__((aligned(16)));

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

#if defined(__GNUC__) || defined(__clang__)
extern long long oa_clock_ms_for(int clockid) __attribute__((weak));
#endif

static unsigned long oafs2_now_sec(void) {
    long long ms = 0;
#if defined(__GNUC__) || defined(__clang__)
    if (oa_clock_ms_for) {
        ms = oa_clock_ms_for(0);
    }
#endif
    if (ms <= 0) {
        return 315532800UL;
    }
    unsigned long sec = (unsigned long)(ms / 1000);
    return sec < 315532800UL ? 315532800UL : sec;
}

static int bytes_equal(const char *a, const char *b, unsigned long n) {
    for (unsigned long i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int oa_streq(const char *a, const char *b) {
    return strcmp(a, b) == 0;
}

static void copy_name(char *dst, const char *src) {
    int i = 0;
    while (i < OA_OAFS2_NAME_MAX && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int write_bitmap(void) {
    for (int i = 0; i < OAFS2_BITMAP_BLOCKS; i++) {
        if (block_write(g_dev, g_super.bitmap_lba + i, 1,
                        g_bitmap + i * OAFS2_SECTOR_SIZE) != 0) {
            return -5;
        }
    }
    return 0;
}

static int bit_used(unsigned long bit) {
    return (g_bitmap[bit / 8] & (1U << (bit % 8))) != 0;
}

static void bit_set(unsigned long bit) {
    g_bitmap[bit / 8] |= (unsigned char)(1U << (bit % 8));
}

static void bit_clear(unsigned long bit) {
    g_bitmap[bit / 8] &= (unsigned char)~(1U << (bit % 8));
}

static int alloc_blocks(unsigned int count, unsigned int *out_lba) {
    if (count == 0) {
        *out_lba = 0;
        return 0;
    }
    unsigned long long sectors = block_capacity(g_dev);
    if (sectors <= g_super.data_start_lba) {
        return -28;
    }
    unsigned long max_blocks = (unsigned long)(sectors - g_super.data_start_lba);
    if (max_blocks > OAFS2_BITMAP_BYTES * 8) {
        max_blocks = OAFS2_BITMAP_BYTES * 8;
    }
    if (count > max_blocks) {
        return -28;
    }
    for (unsigned long start = 0; start + count <= max_blocks; start++) {
        int free_run = 1;
        for (unsigned long i = 0; i < count; i++) {
            if (bit_used(start + i)) {
                free_run = 0;
                break;
            }
        }
        if (!free_run) {
            continue;
        }
        for (unsigned long i = 0; i < count; i++) {
            bit_set(start + i);
        }
        if (write_bitmap() != 0) {
            return -5;
        }
        *out_lba = g_super.data_start_lba + (unsigned int)start;
        return 0;
    }
    return -28;
}

static int free_blocks(unsigned int lba, unsigned int count) {
    if (lba == 0 || count == 0) {
        return 0;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (lba + i < g_super.data_start_lba) {
            continue;
        }
        unsigned long bit = lba + i - g_super.data_start_lba;
        if (bit < OAFS2_BITMAP_BYTES * 8) {
            bit_clear(bit);
        }
    }
    return write_bitmap();
}

static int read_inode(int ino, oafs2_inode_t *out) {
    if (!g_ready || ino < 0 || ino >= OAFS2_INODE_MAX) {
        return -22;
    }
    *out = g_inodes[ino];
    return out->used ? 0 : -2;
}

static int write_inode(int ino) {
    if (ino < 0 || ino >= OAFS2_INODE_MAX) {
        return -22;
    }
    unsigned long offset = (unsigned long)ino * OAFS2_INODE_SIZE;
    unsigned long lba = g_super.inode_table_lba + offset / OAFS2_SECTOR_SIZE;
    unsigned long within = offset % OAFS2_SECTOR_SIZE;
    if (block_read(g_dev, lba, 1, g_sector) != 0) {
        return -5;
    }
    memcpy(g_sector + within, &g_inodes[ino], OAFS2_INODE_SIZE);
    return block_write(g_dev, lba, 1, g_sector);
}

static int alloc_inode(void) {
    for (int i = 1; i < OAFS2_INODE_MAX; i++) {
        if (!g_inodes[i].used) {
            return i;
        }
    }
    return -28;
}

static int dir_find(int ino, const char *name, int *child, int *child_type) {
    oafs2_inode_t dir;
    int rc = read_inode(ino, &dir);
    if (rc < 0) {
        return rc;
    }
    if (dir.type != OA_OAFS2_TYPE_DIR) {
        return -20;
    }
    for (unsigned int b = 0; b < dir.blocks; b++) {
        if (block_read(g_dev, dir.first_block + b, 1, g_sector) != 0) {
            return -5;
        }
        oafs2_dirent_t *entries = (oafs2_dirent_t *)g_sector;
        for (int e = 0; e < OAFS2_DIRENTS_PER_BLOCK; e++) {
            if (entries[e].inode == 0xffffffffU || entries[e].name[0] == 0) {
                continue;
            }
            char entry_name[OA_OAFS2_NAME_MAX + 1];
            copy_name(entry_name, entries[e].name);
            if (oa_streq(entry_name, name)) {
                *child = (int)entries[e].inode;
                *child_type = (int)entries[e].type;
                return 0;
            }
        }
    }
    return -2;
}

static int dir_add(int parent, const char *name, int ino, int type) {
    oafs2_inode_t dir;
    int rc = read_inode(parent, &dir);
    if (rc < 0) {
        return rc;
    }
    if (dir.type != OA_OAFS2_TYPE_DIR) {
        return -20;
    }
    for (unsigned int b = 0; b < dir.blocks; b++) {
        if (block_read(g_dev, dir.first_block + b, 1, g_sector) != 0) {
            return -5;
        }
        oafs2_dirent_t *entries = (oafs2_dirent_t *)g_sector;
        for (int e = 0; e < OAFS2_DIRENTS_PER_BLOCK; e++) {
            if (entries[e].inode == 0xffffffffU || entries[e].name[0] == 0) {
                memset(&entries[e], 0, OAFS2_DIRENT_SIZE);
                copy_name(entries[e].name, name);
                entries[e].inode = (unsigned int)ino;
                entries[e].type = (unsigned int)type;
                return block_write(g_dev, dir.first_block + b, 1, g_sector);
            }
        }
    }
    return -28;
}

static int dir_remove(int parent, const char *name) {
    oafs2_inode_t dir;
    int rc = read_inode(parent, &dir);
    if (rc < 0) {
        return rc;
    }
    if (dir.type != OA_OAFS2_TYPE_DIR) {
        return -20;
    }
    for (unsigned int b = 0; b < dir.blocks; b++) {
        if (block_read(g_dev, dir.first_block + b, 1, g_sector) != 0) {
            return -5;
        }
        oafs2_dirent_t *entries = (oafs2_dirent_t *)g_sector;
        for (int e = 0; e < OAFS2_DIRENTS_PER_BLOCK; e++) {
            if (entries[e].inode == 0xffffffffU || entries[e].name[0] == 0) {
                continue;
            }
            char entry_name[OA_OAFS2_NAME_MAX + 1];
            copy_name(entry_name, entries[e].name);
            if (oa_streq(entry_name, name)) {
                memset(&entries[e], 0, OAFS2_DIRENT_SIZE);
                return block_write(g_dev, dir.first_block + b, 1, g_sector);
            }
        }
    }
    return -2;
}

static int create_node(int parent, const char *name, int type, int *ino_out) {
    oafs2_inode_t dir;
    int rc = read_inode(parent, &dir);
    if (rc < 0) {
        return rc;
    }
    if (dir.type != OA_OAFS2_TYPE_DIR || !name || !name[0]) {
        return -22;
    }
    int existing = -1;
    int existing_type = 0;
    if (dir_find(parent, name, &existing, &existing_type) == 0) {
        return -17;
    }

    int ino = alloc_inode();
    if (ino < 0) {
        return ino;
    }
    unsigned int first_block = 0;
    unsigned int blocks = 0;
    if (type == OA_OAFS2_TYPE_DIR) {
        rc = alloc_blocks(1, &first_block);
        if (rc < 0) {
            return rc;
        }
        memset(g_sector, 0, OAFS2_SECTOR_SIZE);
        if (block_write(g_dev, first_block, 1, g_sector) != 0) {
            free_blocks(first_block, 1);
            return -5;
        }
        blocks = 1;
    }

    memset(&g_inodes[ino], 0, sizeof(oafs2_inode_t));
    g_inodes[ino].used = 1;
    g_inodes[ino].type = (unsigned int)type;
    g_inodes[ino].parent = (unsigned int)parent;
    g_inodes[ino].first_block = first_block;
    g_inodes[ino].blocks = blocks;
    g_inodes[ino].size = (unsigned int)(blocks * OAFS2_SECTOR_SIZE);
    g_inodes[ino].atime = (unsigned int)oafs2_now_sec();
    g_inodes[ino].mtime = g_inodes[ino].atime;
    g_inodes[ino].ctime = g_inodes[ino].atime;

    rc = dir_add(parent, name, ino, type);
    if (rc < 0) {
        free_blocks(first_block, blocks);
        memset(&g_inodes[ino], 0, sizeof(oafs2_inode_t));
        return rc;
    }
    rc = write_inode(ino);
    if (rc < 0) {
        return rc;
    }
    *ino_out = ino;
    return 0;
}

int oafs2_mount(int dev) {
    if (dev < 0) {
        return -2;
    }
    g_dev = dev;
    if (g_ready) {
        return 0;
    }
    unsigned long long sectors = block_capacity(g_dev);
    if (sectors <= OAFS2_BASE_LBA) {
        return -22;
    }
    if (block_read(g_dev, OAFS2_BASE_LBA, 1, g_sector) != 0) {
        return -5;
    }
    oafs2_super_t *super = (oafs2_super_t *)g_sector;
    if (!bytes_equal(super->magic, OAFS2_MAGIC, 8) ||
        super->version != OAFS2_VERSION ||
        super->block_size != OAFS2_SECTOR_SIZE ||
        super->inode_count != OAFS2_INODE_MAX ||
        super->inode_table_blocks == 0 ||
        super->bitmap_blocks == 0) {
        return -22;
    }
    if ((unsigned long long)super->inode_table_lba +
            super->inode_table_blocks > sectors ||
        (unsigned long long)super->bitmap_lba + super->bitmap_blocks > sectors ||
        (unsigned long long)super->data_start_lba > sectors ||
        super->bitmap_blocks != OAFS2_BITMAP_BLOCKS) {
        return -22;
    }
    memcpy(&g_super, super, sizeof(g_super));

    for (int i = 0; i < (int)g_super.inode_table_blocks; i++) {
        if (block_read(g_dev, g_super.inode_table_lba + i, 1, g_sector) != 0) {
            return -5;
        }
        memcpy((unsigned char *)g_inodes + i * OAFS2_SECTOR_SIZE, g_sector,
               OAFS2_SECTOR_SIZE);
    }
    for (int i = 0; i < OAFS2_BITMAP_BLOCKS; i++) {
        if (block_read(g_dev, g_super.bitmap_lba + i, 1, g_sector) != 0) {
            return -5;
        }
        memcpy(g_bitmap + i * OAFS2_SECTOR_SIZE, g_sector, OAFS2_SECTOR_SIZE);
    }
    g_ready = 1;
    return 0;
}

int oafs2_lookup(const char *path) {
    if (!g_ready || !path || path[0] != '/') {
        return -22;
    }
    int cur = (int)g_super.root_inode;
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            return cur;
        }
        char comp[OA_OAFS2_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= OA_OAFS2_NAME_MAX) {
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

int oafs2_lookup_parent(const char *path, int *parent, char *name,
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
    int ino = oafs2_lookup(parent_path);
    if (ino < 0) {
        return ino;
    }
    *parent = ino;
    return 0;
}

long oafs2_read(int ino, unsigned long offset, void *buf, unsigned long len) {
    if (!g_ready || !buf) {
        return -22;
    }
    oafs2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_OAFS2_TYPE_FILE) {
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
        unsigned long pos = offset + done;
        unsigned long lba = node.first_block + pos / OAFS2_SECTOR_SIZE;
        unsigned long within = pos % OAFS2_SECTOR_SIZE;
        unsigned long remaining = len - done;
        unsigned char *dst = (unsigned char *)buf + done;
        if (within == 0 && remaining >= OAFS2_SECTOR_SIZE &&
            (((unsigned long)dst) & 3UL) == 0) {
            unsigned long sectors = remaining / OAFS2_SECTOR_SIZE;
            if (sectors > 2048UL) {
                sectors = 2048UL;
            }
            if (block_read(g_dev, lba, (unsigned int)sectors, dst) != 0) {
                return -5;
            }
            done += sectors * OAFS2_SECTOR_SIZE;
            continue;
        }
        unsigned long chunk = OAFS2_SECTOR_SIZE - within;
        if (chunk > remaining) {
            chunk = remaining;
        }
        if (block_read(g_dev, lba, 1, g_sector) != 0) {
            return -5;
        }
        memcpy(dst, g_sector + within, chunk);
        done += chunk;
    }
    return (long)done;
}

long oafs2_write(int ino, unsigned long offset, const void *buf,
                 unsigned long len) {
    if (!g_ready || (!buf && len)) {
        return -22;
    }
    if (len == 0) {
        return 0;
    }
    oafs2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_OAFS2_TYPE_FILE) {
        return -21;
    }
    if (offset + len < offset) {
        return -22;
    }

    unsigned long new_size = offset + len;
    unsigned int needed = (unsigned int)((new_size + OAFS2_SECTOR_SIZE - 1) /
                                         OAFS2_SECTOR_SIZE);
    if (needed > node.blocks) {
        unsigned int new_first = 0;
        rc = alloc_blocks(needed, &new_first);
        if (rc < 0) {
            return rc;
        }
        for (unsigned int b = 0; b < node.blocks; b++) {
            if (block_read(g_dev, node.first_block + b, 1, g_sector) != 0) {
                free_blocks(new_first, needed);
                return -5;
            }
            if (block_write(g_dev, new_first + b, 1, g_sector) != 0) {
                free_blocks(new_first, needed);
                return -5;
            }
        }
        for (unsigned int b = node.blocks; b < needed; b++) {
            memset(g_sector, 0, OAFS2_SECTOR_SIZE);
            if (block_write(g_dev, new_first + b, 1, g_sector) != 0) {
                free_blocks(new_first, needed);
                return -5;
            }
        }
        if (node.blocks > 0) {
            free_blocks(node.first_block, node.blocks);
        }
        node.first_block = new_first;
        node.blocks = needed;
    }

    if (offset > node.size) {
        unsigned long pos = node.size;
        memset(g_sector, 0, OAFS2_SECTOR_SIZE);
        while (pos < offset) {
            unsigned long lba = node.first_block + pos / OAFS2_SECTOR_SIZE;
            unsigned long within = pos % OAFS2_SECTOR_SIZE;
            unsigned long chunk = OAFS2_SECTOR_SIZE - within;
            if (chunk > offset - pos) {
                chunk = offset - pos;
            }
            if (within || chunk < OAFS2_SECTOR_SIZE) {
                if (block_read(g_dev, lba, 1, g_sector) != 0) {
                    return -5;
                }
            }
            memset(g_sector + within, 0, chunk);
            if (block_write(g_dev, lba, 1, g_sector) != 0) {
                return -5;
            }
            pos += chunk;
        }
    }

    unsigned long done = 0;
    while (done < len) {
        unsigned long pos = offset + done;
        unsigned long lba = node.first_block + pos / OAFS2_SECTOR_SIZE;
        unsigned long within = pos % OAFS2_SECTOR_SIZE;
        unsigned long chunk = OAFS2_SECTOR_SIZE - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        if (within || chunk < OAFS2_SECTOR_SIZE) {
            if (block_read(g_dev, lba, 1, g_sector) != 0) {
                return -5;
            }
        }
        memcpy(g_sector + within, (const unsigned char *)buf + done, chunk);
        if (block_write(g_dev, lba, 1, g_sector) != 0) {
            return -5;
        }
        done += chunk;
    }

    if (new_size > node.size) {
        node.size = (unsigned int)new_size;
    }
    unsigned int now = (unsigned int)oafs2_now_sec();
    node.atime = now;
    node.mtime = now;
    node.ctime = now;
    g_inodes[ino] = node;
    rc = write_inode(ino);
    if (rc < 0) {
        return rc;
    }
    return (long)len;
}

int oafs2_truncate(int ino, unsigned long size) {
    if (!g_ready) {
        return -22;
    }
    oafs2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_OAFS2_TYPE_FILE) {
        return -21;
    }
    if (size > node.size) {
        return -38;
    }
    if (size == 0) {
        if (node.blocks > 0) {
            rc = free_blocks(node.first_block, node.blocks);
            if (rc < 0) {
                return rc;
            }
        }
        node.first_block = 0;
        node.blocks = 0;
    }
    node.size = (unsigned int)size;
    unsigned int now = (unsigned int)oafs2_now_sec();
    node.atime = now;
    node.mtime = now;
    node.ctime = now;
    g_inodes[ino] = node;
    return write_inode(ino);
}

int oafs2_create_file(int parent, const char *name, int *ino_out) {
    return create_node(parent, name, OA_OAFS2_TYPE_FILE, ino_out);
}

int oafs2_mkdir(int parent, const char *name, int *ino_out) {
    return create_node(parent, name, OA_OAFS2_TYPE_DIR, ino_out);
}

int oafs2_unlink(int parent, const char *name) {
    int ino = -1;
    int type = 0;
    int rc = dir_find(parent, name, &ino, &type);
    if (rc < 0) {
        return rc;
    }
    if (type != OA_OAFS2_TYPE_FILE) {
        return -21;
    }
    oafs2_inode_t node;
    rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.blocks > 0) {
        rc = free_blocks(node.first_block, node.blocks);
        if (rc < 0) {
            return rc;
        }
    }
    memset(&g_inodes[ino], 0, sizeof(oafs2_inode_t));
    rc = write_inode(ino);
    if (rc < 0) {
        return rc;
    }
    return dir_remove(parent, name);
}

int oafs2_rmdir(int parent, const char *name) {
    int ino = -1;
    int type = 0;
    int rc = dir_find(parent, name, &ino, &type);
    if (rc < 0) {
        return rc;
    }
    if (type != OA_OAFS2_TYPE_DIR) {
        return -20;
    }
    oafs2_inode_t node;
    rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    for (unsigned int b = 0; b < node.blocks; b++) {
        if (block_read(g_dev, node.first_block + b, 1, g_sector) != 0) {
            return -5;
        }
        oafs2_dirent_t *entries = (oafs2_dirent_t *)g_sector;
        for (int e = 0; e < OAFS2_DIRENTS_PER_BLOCK; e++) {
            if (entries[e].inode != 0xffffffffU && entries[e].name[0] != 0) {
                return -39;
            }
        }
    }
    if (node.blocks > 0) {
        rc = free_blocks(node.first_block, node.blocks);
        if (rc < 0) {
            return rc;
        }
    }
    memset(&g_inodes[ino], 0, sizeof(oafs2_inode_t));
    rc = write_inode(ino);
    if (rc < 0) {
        return rc;
    }
    return dir_remove(parent, name);
}

long oafs2_readdir(int ino, unsigned long index, oa_oafs2_dirent_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    oafs2_inode_t dir;
    int rc = read_inode(ino, &dir);
    if (rc < 0) {
        return rc;
    }
    if (dir.type != OA_OAFS2_TYPE_DIR) {
        return -20;
    }

    unsigned long seen = 0;
    for (unsigned int b = 0; b < dir.blocks; b++) {
        if (block_read(g_dev, dir.first_block + b, 1, g_sector) != 0) {
            return -5;
        }
        oafs2_dirent_t *entries = (oafs2_dirent_t *)g_sector;
        for (int e = 0; e < OAFS2_DIRENTS_PER_BLOCK; e++) {
            if (entries[e].inode == 0xffffffffU || entries[e].name[0] == 0) {
                continue;
            }
            if (seen == index) {
                out->type = (int)entries[e].type;
                copy_name(out->name, entries[e].name);
                return 1;
            }
            seen++;
        }
    }
    return 0;
}

int oafs2_stat(int ino, oa_oafs2_stat_t *out) {
    if (!g_ready || !out) {
        return -22;
    }
    oafs2_inode_t node;
    int rc = read_inode(ino, &node);
    if (rc < 0) {
        return rc;
    }
    out->type = (int)node.type;
    out->size = node.size;
    out->atime = node.atime;
    out->mtime = node.mtime;
    out->ctime = node.ctime;
    return 0;
}
