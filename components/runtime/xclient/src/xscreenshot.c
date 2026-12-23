/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-23
 *
 * PNG screenshot encoder for an xclient window surface.
 *
 * Window shared-memory surfaces are upright logical buffers owned by the
 * client process, so screenshots are encoded directly from the client
 * framebuffer without going through xserver IPC.  Pixels use PNG Paeth
 * filtering and a compact fixed-Huffman LZ77 deflate stream so a full
 * 2560x1600 screenshot fits comfortably on small FAT32 boot cards.  Output
 * is streamed to VFS in 64 KiB chunks instead of buffering a full image.
 */

#include "xscreenshot.h"
#include "libuser.h"
#include "mk.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define XS_MAX_WIDTH XSCREENSHOT_MAX_WIDTH
#define XS_PNG_OUT_SIZE 65536UL
#define XS_IDAT_SIZE 16384UL
#define XS_LZ_WINDOW 32768U
#define XS_LZ_MASK (XS_LZ_WINDOW - 1U)
#define XS_LZ_HASH_BITS 13
#define XS_LZ_HASH_SIZE (1U << XS_LZ_HASH_BITS)
#define XS_LZ_CHAIN 32

static u8 g_out[XS_PNG_OUT_SIZE];
static u8 g_idat[XS_IDAT_SIZE];
static u8 g_row[XS_MAX_WIDTH * 3];
static u8 g_prev[XS_MAX_WIDTH * 3];
static u8 g_filt[XS_MAX_WIDTH * 3 + 1];
static u16 g_huff_code[288];
static u8 g_huff_len[288];
static int g_huff_ready;
static u32 g_crc_table[256];
static int g_crc_ready;

static u16 g_lz_head[XS_LZ_HASH_SIZE];
static u16 g_lz_prev[XS_LZ_WINDOW];
static u8 g_lz_ring[XS_LZ_WINDOW];
static u64 g_lz_abs;

typedef struct {
    int fd;
    int err;
    unsigned long total;
    unsigned long used;
} xs_out_t;

typedef struct {
    xs_out_t *out;
    unsigned long len;
} xs_idat_t;

typedef struct {
    xs_idat_t *idat;
    u32 bitbuf;
    int bitcnt;
} xs_bw_t;

static void xs_put_be32(u8 *dst, u32 v) {
    dst[0] = (u8)(v >> 24);
    dst[1] = (u8)(v >> 16);
    dst[2] = (u8)(v >> 8);
    dst[3] = (u8)v;
}

static void xs_crc_init(void) {
    if (g_crc_ready) {
        return;
    }
    for (u32 i = 0; i < 256; i++) {
        u32 c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        }
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

static u32 xs_crc_update(u32 crc, const u8 *data, unsigned long len) {
    for (unsigned long i = 0; i < len; i++) {
        crc = g_crc_table[(crc ^ data[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc;
}

static void xs_huff_init(void) {
    if (g_huff_ready) {
        return;
    }
    for (int sym = 0; sym < 288; sym++) {
        u32 code;
        int len;
        if (sym <= 143) {
            code = 0x30U + (u32)sym;
            len = 8;
        } else if (sym <= 255) {
            code = 0x190U + (u32)(sym - 144);
            len = 9;
        } else if (sym <= 279) {
            code = (u32)(sym - 256);
            len = 7;
        } else {
            code = 0xC0U + (u32)(sym - 280);
            len = 8;
        }
        g_huff_code[sym] = (u16)code;
        g_huff_len[sym] = (u8)len;
    }
    g_huff_ready = 1;
}

static int xs_out_flush(xs_out_t *o) {
    if (o->err) {
        return -1;
    }
    unsigned long off = 0;
    while (off < o->used) {
        long n = oa_write_sync(o->fd, g_out + off, o->used - off);
        if (n <= 0) {
            o->err = -5;
            return -1;
        }
        off += (unsigned long)n;
        o->total += (unsigned long)n;
    }
    o->used = 0;
    return 0;
}

static void xs_out_put(xs_out_t *o, const void *data, unsigned long len) {
    if (o->err) {
        return;
    }
    const u8 *p = (const u8 *)data;
    while (len > 0) {
        unsigned long space = XS_PNG_OUT_SIZE - o->used;
        unsigned long take = len < space ? len : space;
        memcpy(g_out + o->used, p, take);
        o->used += take;
        p += take;
        len -= take;
        if (o->used == XS_PNG_OUT_SIZE) {
            (void)xs_out_flush(o);
        }
    }
}

static void xs_idat_flush(xs_idat_t *id) {
    if (!id || !id->out || id->out->err || id->len == 0) {
        return;
    }
    u8 hdr[8];
    xs_put_be32(hdr, (u32)id->len);
    memcpy(hdr + 4, "IDAT", 4);
    u32 crc = xs_crc_update(0xFFFFFFFFU, hdr + 4, 4);
    crc = xs_crc_update(crc, g_idat, id->len) ^ 0xFFFFFFFFU;
    u8 tail[4];
    xs_put_be32(tail, crc);
    xs_out_put(id->out, hdr, 8);
    xs_out_put(id->out, g_idat, id->len);
    xs_out_put(id->out, tail, 4);
    id->len = 0;
}

static void xs_idat_put(xs_idat_t *id, const void *data, unsigned long len) {
    if (!id || !id->out || id->out->err || len == 0) {
        return;
    }
    const u8 *p = (const u8 *)data;
    while (len > 0) {
        if (id->len == XS_IDAT_SIZE) {
            xs_idat_flush(id);
            if (id->out->err) {
                return;
            }
        }
        unsigned long space = XS_IDAT_SIZE - id->len;
        unsigned long take = len < space ? len : space;
        memcpy(g_idat + id->len, p, take);
        id->len += take;
        p += take;
        len -= take;
    }
}

static void xs_idat_byte(xs_idat_t *id, u8 b) {
    if (id->len == XS_IDAT_SIZE) {
        xs_idat_flush(id);
        if (id->out->err) {
            return;
        }
    }
    g_idat[id->len++] = b;
}

static void xs_bw_bits(xs_bw_t *bw, u32 value, int count) {
    if (count <= 0) {
        return;
    }
    bw->bitbuf |= (value & ((1U << count) - 1U)) << bw->bitcnt;
    bw->bitcnt += count;
    while (bw->bitcnt >= 8) {
        xs_idat_byte(bw->idat, (u8)(bw->bitbuf & 0xFFU));
        bw->bitbuf >>= 8;
        bw->bitcnt -= 8;
    }
}

/* Deflate Huffman codes are emitted most-significant bit first. */
static void xs_bw_code(xs_bw_t *bw, u32 code, int len) {
    u32 rev = 0;
    for (int i = 0; i < len; i++) {
        rev = (rev << 1) | ((code >> i) & 1U);
    }
    xs_bw_bits(bw, rev, len);
}

static void xs_bw_flush(xs_bw_t *bw) {
    if (bw->bitcnt > 0) {
        xs_idat_byte(bw->idat, (u8)(bw->bitbuf & 0xFFU));
        bw->bitbuf = 0;
        bw->bitcnt = 0;
    }
}

static void xs_adler_update(u32 *a, u32 *b, const u8 *data,
                            unsigned long len) {
    u32 s1 = *a;
    u32 s2 = *b;
    while (len > 0) {
        unsigned long n = len > 5552UL ? 5552UL : len;
        len -= n;
        while (n--) {
            s1 += *data++;
            s2 += s1;
        }
        s1 %= 65521U;
        s2 %= 65521U;
    }
    *a = s1;
    *b = s2;
}

static int xs_paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p - a;
    if (pa < 0) pa = -pa;
    int pb = p - b;
    if (pb < 0) pb = -pb;
    int pc = p - c;
    if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc) {
        return a;
    }
    if (pb <= pc) {
        return b;
    }
    return c;
}

static u32 xs_lz_hash(u8 a, u8 b, u8 c) {
    u32 v = ((u32)a << 16) | ((u32)b << 8) | (u32)c;
    return (v * 2654435761U) >> (32 - XS_LZ_HASH_BITS);
}

static void xs_lz_insert(u64 pos, u8 a, u8 b, u8 c) {
    u32 h = xs_lz_hash(a, b, c);
    u16 p16 = (u16)(pos & XS_LZ_MASK);
    g_lz_prev[p16] = g_lz_head[h];
    g_lz_head[h] = p16;
}

static u8 xs_lz_byte(u64 row_base, const u8 *data, u64 pos) {
    if (pos >= row_base) {
        return data[pos - row_base];
    }
    return g_lz_ring[pos & XS_LZ_MASK];
}

static void xs_emit_literal(xs_bw_t *bw, u8 value) {
    xs_bw_code(bw, g_huff_code[value], g_huff_len[value]);
}

static void xs_emit_match(xs_bw_t *bw, unsigned int len,
                          unsigned int dist) {
    static const u16 len_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
    };
    static const u8 len_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
    };
    static const u16 dist_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
        6145, 8193, 12289, 16385, 24577,
    };
    static const u8 dist_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
    };
    int li = 0;
    while (li < 28 && len >= len_base[li + 1]) {
        li++;
    }
    int sym = 257 + li;
    xs_bw_code(bw, g_huff_code[sym], g_huff_len[sym]);
    if (len_extra[li] != 0) {
        xs_bw_bits(bw, len - len_base[li], len_extra[li]);
    }
    int di = 0;
    while (di < 29 && dist >= dist_base[di + 1]) {
        di++;
    }
    xs_bw_code(bw, (u32)di, 5);
    if (dist_extra[di] != 0) {
        xs_bw_bits(bw, dist - dist_base[di], dist_extra[di]);
    }
}

static void xs_deflate_row(xs_bw_t *bw, const u8 *data, unsigned int len) {
    u64 row_base = g_lz_abs;
    unsigned int i = 0;
    while (i < len) {
        u64 cur_abs = row_base + i;
        int max_len = (int)(len - i);
        if (max_len > 258) {
            max_len = 258;
        }
        int best_len = 0;
        unsigned int best_dist = 0;
        if (i + 2 < len) {
            u32 h = xs_lz_hash(data[i], data[i + 1], data[i + 2]);
            u16 cur = g_lz_head[h];
            int tries = 0;
            while (cur != 0xFFFFU && tries++ < XS_LZ_CHAIN) {
                unsigned int pos16 = (unsigned int)(cur_abs & XS_LZ_MASK);
                unsigned int dist = (pos16 - (unsigned int)cur) & XS_LZ_MASK;
                if (dist == 0 || (u64)dist > cur_abs) {
                    break;
                }
                u64 cand = cur_abs - dist;
                if (xs_lz_byte(row_base, data, cand) != data[i] ||
                    xs_lz_byte(row_base, data, cand + 1) != data[i + 1] ||
                    xs_lz_byte(row_base, data, cand + 2) != data[i + 2]) {
                    cur = g_lz_prev[cur];
                    continue;
                }
                int ml = 3;
                while (ml < max_len &&
                       xs_lz_byte(row_base, data, cand + (u64)ml) ==
                           data[i + (unsigned int)ml]) {
                    ml++;
                }
                if (ml > best_len) {
                    best_len = ml;
                    best_dist = dist;
                    if (ml == max_len) {
                        break;
                    }
                }
                cur = g_lz_prev[cur];
            }
        }
        if (best_len >= 3) {
            xs_emit_match(bw, (unsigned int)best_len, best_dist);
            for (int j = 0; j < best_len; j++) {
                u64 pos = cur_abs + (u64)j;
                unsigned int idx = i + (unsigned int)j;
                g_lz_ring[pos & XS_LZ_MASK] = data[idx];
                if (idx + 2 < len) {
                    xs_lz_insert(pos, data[idx], data[idx + 1],
                                 data[idx + 2]);
                }
            }
            i += (unsigned int)best_len;
        } else {
            xs_emit_literal(bw, data[i]);
            g_lz_ring[cur_abs & XS_LZ_MASK] = data[i];
            if (i + 2 < len) {
                xs_lz_insert(cur_abs, data[i], data[i + 1], data[i + 2]);
            }
            i++;
        }
    }
    g_lz_abs += len;
}

long xscreenshot_save_png(const char *path,
                          const xscreenshot_image_t *image,
                          unsigned int x, unsigned int y,
                          unsigned int width, unsigned int height,
                          unsigned int *out_w, unsigned int *out_h) {
    if (!path || !path[0] || !image || !image->pixels) {
        return -22;
    }
    unsigned int buf_w = image->width;
    unsigned int buf_h = image->height;
    unsigned int pitch = image->stride;
    if (buf_w == 0 || buf_h == 0 || buf_w > XS_MAX_WIDTH ||
        pitch < buf_w * 4UL) {
        return -22;
    }
    if (width == 0 || height == 0) {
        x = 0;
        y = 0;
        width = buf_w;
        height = buf_h;
    } else {
        if (x >= buf_w || y >= buf_h) {
            return -22;
        }
        if (width > buf_w - x) {
            width = buf_w - x;
        }
        if (height > buf_h - y) {
            height = buf_h - y;
        }
    }
    unsigned int w = width;
    unsigned int h = height;
    int fd = (int)oa_open(path, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd < 0) {
        return -5;
    }
    xs_crc_init();
    xs_huff_init();
    xs_out_t out;
    memset(&out, 0, sizeof(out));
    out.fd = fd;

    static const u8 sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    xs_out_put(&out, sig, sizeof(sig));

    u8 ihdr[13];
    xs_put_be32(ihdr, w);
    xs_put_be32(ihdr + 4, h);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 2;  /* color type: RGB */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filtering */
    ihdr[12] = 0; /* no interlace */
    u8 chunk_hdr[8];
    xs_put_be32(chunk_hdr, 13);
    memcpy(chunk_hdr + 4, "IHDR", 4);
    xs_out_put(&out, chunk_hdr, 8);
    xs_out_put(&out, ihdr, sizeof(ihdr));
    u32 ihdr_crc =
        xs_crc_update(0xFFFFFFFFU, (const u8 *)"IHDR", 4);
    ihdr_crc = xs_crc_update(ihdr_crc, ihdr, sizeof(ihdr)) ^ 0xFFFFFFFFU;
    xs_put_be32(chunk_hdr, ihdr_crc);
    xs_out_put(&out, chunk_hdr, 4);

    xs_idat_t idat;
    memset(&idat, 0, sizeof(idat));
    idat.out = &out;
    static const u8 zhdr[2] = {0x78, 0x01};
    xs_idat_put(&idat, zhdr, sizeof(zhdr));

    memset(g_lz_head, 0xFF, sizeof(g_lz_head));
    g_lz_abs = 0;
    xs_bw_t bw;
    memset(&bw, 0, sizeof(bw));
    bw.idat = &idat;
    /* Final fixed-Huffman deflate block: BFINAL=1, BTYPE=01. */
    xs_bw_bits(&bw, 3, 3);

    u32 adler_a = 1;
    u32 adler_b = 0;
    const u32 *pixels = (const u32 *)image->pixels;
    unsigned long stride_px = pitch / 4UL;
    unsigned long row_bytes = 1UL + (unsigned long)w * 3UL;
    int have_prev = 0;
    for (unsigned int row_i = 0; row_i < h; row_i++) {
        const u32 *src =
            pixels + (unsigned long)(y + row_i) * stride_px + x;
        u8 *dst = g_row;
        for (unsigned int i = 0; i < w; i++) {
            u32 p = src[i];
            dst[0] = (u8)(p >> 16);
            dst[1] = (u8)(p >> 8);
            dst[2] = (u8)p;
            dst += 3;
        }
        g_filt[0] = 4; /* PNG Paeth filter */
        unsigned long rgb_len = (unsigned long)w * 3UL;
        for (unsigned long i = 0; i < rgb_len; i++) {
            int left = i >= 3UL ? (int)g_row[i - 3UL] : 0;
            int up = have_prev ? (int)g_prev[i] : 0;
            int upleft = (have_prev && i >= 3UL) ? (int)g_prev[i - 3UL] : 0;
            int pred = xs_paeth(left, up, upleft);
            g_filt[1UL + i] = (u8)((int)g_row[i] - pred);
        }
        xs_adler_update(&adler_a, &adler_b, g_filt, row_bytes);
        xs_deflate_row(&bw, g_filt, (unsigned int)row_bytes);
        memcpy(g_prev, g_row, rgb_len);
        have_prev = 1;
        if (out.err) {
            break;
        }
    }

    /* End-of-block symbol 256 (fixed code length 7, code 0). */
    xs_bw_code(&bw, g_huff_code[256], g_huff_len[256]);
    xs_bw_flush(&bw);
    u8 adler_be[4];
    xs_put_be32(adler_be, (adler_b << 16) | adler_a);
    xs_idat_put(&idat, adler_be, sizeof(adler_be));
    xs_idat_flush(&idat);

    static const u8 iend[12] = {0, 0, 0, 0, 'I', 'E', 'N', 'D',
                                0xAE, 0x42, 0x60, 0x82};
    xs_out_put(&out, iend, sizeof(iend));
    (void)xs_out_flush(&out);
    int rc = out.err;
    (void)oa_fsync(fd);
    (void)oa_close(fd);
    if (rc != 0) {
        return rc;
    }
    if (out_w) {
        *out_w = w;
    }
    if (out_h) {
        *out_h = h;
    }
    return (long)out.total;
}
