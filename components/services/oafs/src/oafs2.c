/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "oafs2.h"
#include "block.h"

#define OAFS2_MAGIC "OAFS2\0\0\0"
#define OAFS2_VERSION 2
#define OAFS2_SECTOR_SIZE 512
#define OAFS2_BASE_LBA 2048
#define OAFS2_INODE_SIZE 128
#define OAFS2_DIRENT_SIZE 64
#define OAFS2_DIRENTS_PER_BLOCK (OAFS2_SECTOR_SIZE / OAFS2_DIRENT_SIZE)

typedef struct {
    char magic[8];
    unsigned int version;
    unsigned int block_size;
    unsigned int inode_count;
    unsigned int inode_table_lba;
    unsigned int inode_table_blocks;
    unsigned int data_start_lba;
    unsigned int root_inode;
    unsigned char reserved[476];
} oafs2_super_t;

typedef struct {
    unsigned int used;
    unsigned int type;
    unsigned int parent;
    unsigned int first_block;
    unsigned int blocks;
    unsigned int size;
    unsigned int reserved[26];
} oafs2_inode_t;

typedef struct {
    char name[48];
    unsigned int inode;
    unsigned int type;
    unsigned int reserved;
    unsigned int reserved2;
} oafs2_dirent_t;

static int g_ready;
static oafs2_super_t g_super;
static unsigned char g_sector[OAFS2_SECTOR_SIZE] __attribute__((aligned(16)));

int strcmp(const char *a, const char *b);
void *memcpy(void *dst, const void *src, unsigned long n);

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

static int read_inode(int ino, oafs2_inode_t *out) {
    if (!g_ready || ino < 0 || (unsigned int)ino >= g_super.inode_count) {
        return -22;
    }
    unsigned long offset = (unsigned long)ino * OAFS2_INODE_SIZE;
    unsigned long lba = g_super.inode_table_lba + offset / OAFS2_SECTOR_SIZE;
    unsigned long within = offset % OAFS2_SECTOR_SIZE;
    if (within + OAFS2_INODE_SIZE > OAFS2_SECTOR_SIZE) {
        return -22;
    }
    if (block_read(lba, 1, g_sector) != 0) {
        return -5;
    }
    memcpy(out, g_sector + within, OAFS2_INODE_SIZE);
    return out->used ? 0 : -2;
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
        if (block_read(dir.first_block + b, 1, g_sector) != 0) {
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

int oafs2_mount(void) {
    if (g_ready) {
        return 0;
    }
    if (block_init() != 0) {
        return -2;
    }
    unsigned long long sectors = block_capacity();
    if (sectors <= OAFS2_BASE_LBA) {
        return -22;
    }
    if (block_read(OAFS2_BASE_LBA, 1, g_sector) != 0) {
        return -5;
    }
    oafs2_super_t *super = (oafs2_super_t *)g_sector;
    if (!bytes_equal(super->magic, OAFS2_MAGIC, 8) ||
        super->version != OAFS2_VERSION ||
        super->block_size != OAFS2_SECTOR_SIZE ||
        super->inode_count == 0 ||
        super->inode_table_blocks == 0) {
        return -22;
    }
    if ((unsigned long long)super->inode_table_lba +
            super->inode_table_blocks > sectors ||
        (unsigned long long)super->data_start_lba > sectors) {
        return -22;
    }
    memcpy(&g_super, super, sizeof(g_super));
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
        unsigned long chunk = OAFS2_SECTOR_SIZE - within;
        if (chunk > len - done) {
            chunk = len - done;
        }
        if (block_read(lba, 1, g_sector) != 0) {
            return -5;
        }
        memcpy((unsigned char *)buf + done, g_sector + within, chunk);
        done += chunk;
    }
    return (long)done;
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
        if (block_read(dir.first_block + b, 1, g_sector) != 0) {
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
    return 0;
}
