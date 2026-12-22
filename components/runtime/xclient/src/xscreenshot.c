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
 * framebuffer without going through xserver IPC.  The PNG uses stored deflate
 * blocks (no compression dependency).  Output is streamed to VFS in 64 KiB
 * chunks instead of buffering a full 12 MiB image in RAM.
 */

#include "xscreenshot.h"
#include "libuser.h"
#include "mk.h"

#define XS_PNG_OUT_SIZE 65536UL
static unsigned char g_xs_out[XS_PNG_OUT_SIZE];
static unsigned char g_xs_row[XSCREENSHOT_MAX_WIDTH * 3 + 1];
static unsigned int g_xs_crc_table[256];
static int g_xs_crc_ready;

typedef struct {
    int fd;
    int err;
    unsigned long total;
    unsigned long used;
    unsigned int crc;
} xs_png_writer_t;

static void xs_put_be32(unsigned char *dst, unsigned int v) {
    dst[0] = (unsigned char)(v >> 24);
    dst[1] = (unsigned char)(v >> 16);
    dst[2] = (unsigned char)(v >> 8);
    dst[3] = (unsigned char)v;
}

static void xs_crc_init(void) {
    if (g_xs_crc_ready) {
        return;
    }
    for (unsigned int i = 0; i < 256; i++) {
        unsigned int c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        }
        g_xs_crc_table[i] = c;
    }
    g_xs_crc_ready = 1;
}

static unsigned int xs_crc_update(unsigned int crc, const unsigned char *data,
                                  unsigned long len) {
    for (unsigned long i = 0; i < len; i++) {
        crc = g_xs_crc_table[(crc ^ data[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc;
}

static int xs_flush(xs_png_writer_t *w) {
    if (w->err) {
        return -1;
    }
    unsigned long off = 0;
    while (off < w->used) {
        long n = oa_write_sync(w->fd, g_xs_out + off, w->used - off);
        if (n <= 0) {
            w->err = -5;
            return -1;
        }
        off += (unsigned long)n;
        w->total += (unsigned long)n;
    }
    w->used = 0;
    return 0;
}

static void xs_put(xs_png_writer_t *w, const void *data, unsigned long len,
                   int include_crc) {
    if (w->err) {
        return;
    }
    const unsigned char *p = (const unsigned char *)data;
    if (include_crc) {
        w->crc = xs_crc_update(w->crc, p, len);
    }
    while (len > 0) {
        unsigned long space = XS_PNG_OUT_SIZE - w->used;
        unsigned long take = len < space ? len : space;
        memcpy(g_xs_out + w->used, p, take);
        w->used += take;
        p += take;
        len -= take;
        if (w->used == XS_PNG_OUT_SIZE) {
            (void)xs_flush(w);
            if (w->err) {
                return;
            }
        }
    }
}

static void xs_rgb(unsigned char *dst, unsigned int pixel) {
    dst[0] = (unsigned char)(pixel >> 16);
    dst[1] = (unsigned char)(pixel >> 8);
    dst[2] = (unsigned char)pixel;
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
    if (buf_w == 0 || buf_h == 0 || buf_w > XSCREENSHOT_MAX_WIDTH ||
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
    xs_png_writer_t wr;
    memset(&wr, 0, sizeof(wr));
    wr.fd = fd;
    wr.crc = 0xFFFFFFFFU;
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n',
                                         0x1A, '\n'};
    xs_put(&wr, sig, sizeof(sig), 0);

    unsigned char ihdr[13];
    xs_put_be32(ihdr, w);
    xs_put_be32(ihdr + 4, h);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 2;  /* color type: RGB */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filtering */
    ihdr[12] = 0; /* no interlace */
    unsigned char chunk_hdr[8];
    xs_put_be32(chunk_hdr, 13);
    memcpy(chunk_hdr + 4, "IHDR", 4);
    xs_put(&wr, chunk_hdr, 8, 0);
    xs_put(&wr, ihdr, sizeof(ihdr), 0);
    unsigned int ihdr_crc =
        xs_crc_update(0xFFFFFFFFU, (const unsigned char *)"IHDR", 4);
    ihdr_crc = xs_crc_update(ihdr_crc, ihdr, sizeof(ihdr)) ^ 0xFFFFFFFFU;
    xs_put_be32(chunk_hdr, ihdr_crc);
    xs_put(&wr, chunk_hdr, 4, 0);

    unsigned long row_bytes = 1UL + (unsigned long)w * 3UL;
    unsigned long raw_len = (unsigned long)h * row_bytes;
    unsigned long zlen = 2UL + (unsigned long)h * 5UL + raw_len + 4UL;
    xs_put_be32(chunk_hdr, (unsigned int)zlen);
    memcpy(chunk_hdr + 4, "IDAT", 4);
    wr.crc = xs_crc_update(0xFFFFFFFFU, chunk_hdr + 4, 4);
    xs_put(&wr, chunk_hdr, 8, 0);
    static const unsigned char zhdr[2] = {0x78, 0x01};
    xs_put(&wr, zhdr, sizeof(zhdr), 1);

    const unsigned int *pixels = image->pixels;
    unsigned long stride_px = pitch / 4UL;
    unsigned int adler_a = 1;
    unsigned int adler_b = 0;
    for (unsigned int row_i = 0; row_i < h; row_i++) {
        g_xs_row[0] = 0; /* filter type: none */
        const unsigned int *src =
            pixels + (unsigned long)(y + row_i) * stride_px + x;
        unsigned char *dst = g_xs_row + 1;
        for (unsigned int i = 0; i < w; i++) {
            xs_rgb(dst, src[i]);
            dst += 3;
        }
        for (unsigned long i = 0; i < row_bytes; i++) {
            adler_a += g_xs_row[i];
            if (adler_a >= 65521U) {
                adler_a -= 65521U;
            }
            adler_b += adler_a;
            if (adler_b >= 65521U) {
                adler_b -= 65521U;
            }
        }
        unsigned char blk[5];
        unsigned short len16 = (unsigned short)row_bytes;
        blk[0] = (row_i + 1U == h) ? 0x01U : 0x00U;
        blk[1] = (unsigned char)(len16 & 0xFFU);
        blk[2] = (unsigned char)(len16 >> 8);
        unsigned short nlen = (unsigned short)(~len16);
        blk[3] = (unsigned char)(nlen & 0xFFU);
        blk[4] = (unsigned char)(nlen >> 8);
        xs_put(&wr, blk, sizeof(blk), 1);
        xs_put(&wr, g_xs_row, row_bytes, 1);
    }
    unsigned char tail[4];
    xs_put_be32(tail, (adler_b << 16) | adler_a);
    xs_put(&wr, tail, 4, 1);
    xs_put_be32(tail, wr.crc ^ 0xFFFFFFFFU);
    xs_put(&wr, tail, 4, 0);
    static const unsigned char iend[12] = {0, 0, 0, 0, 'I', 'E', 'N', 'D',
                                          0xAE, 0x42, 0x60, 0x82};
    xs_put(&wr, iend, sizeof(iend), 0);
    (void)xs_flush(&wr);
    int rc = wr.err;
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
    return (long)wr.total;
}
