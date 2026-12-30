/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 libpng port test: encode a deterministic 2x2 RGB image into PNG in
 * memory, decode it back with the simplified libpng API and verify every
 * pixel.  The libpng archive is built by ymake via the component prebuild.
 */

#include "libuser.h"
#include "png.h"

#include <string.h>

#define PNG_TEST_CAP 2048U

typedef struct {
    unsigned char *data;
    unsigned long len;
    unsigned long cap;
    int failed;
} png_mem_writer_t;

static void png_test_write(png_structp png, png_bytep data, png_size_t len) {
    png_mem_writer_t *writer = (png_mem_writer_t *)png_get_io_ptr(png);
    if (!writer || writer->failed || writer->len + len > writer->cap) {
        if (writer) {
            writer->failed = 1;
        }
        return;
    }
    memcpy(writer->data + writer->len, data, len);
    writer->len += (unsigned long)len;
}

static void png_test_flush(png_structp png) {
    (void)png;
}

static int encode_png(unsigned char *out, unsigned long cap,
                      unsigned long *out_len) {
    static unsigned char pixels[12] = {
        255, 0, 0, 0, 255, 0,
        0, 0, 255, 255, 255, 255,
    };
    png_mem_writer_t writer;
    writer.data = out;
    writer.len = 0;
    writer.cap = cap;
    writer.failed = 0;

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, 0, 0, 0);
    if (!png) {
        return -1;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, 0);
        return -1;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return -1;
    }
    png_set_write_fn(png, &writer, png_test_write, png_test_flush);
    png_set_IHDR(png, info, 2, 2, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    png_bytep rows[2] = {pixels, pixels + 6};
    png_write_image(png, rows);
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    if (writer.failed) {
        return -1;
    }
    *out_len = writer.len;
    return 0;
}

static int decode_png(const unsigned char *data, unsigned long len) {
    static const unsigned char expect[12] = {
        255, 0, 0, 0, 255, 0,
        0, 0, 255, 255, 255, 255,
    };
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, data, (png_size_t)len)) {
        return -1;
    }
    image.format = PNG_FORMAT_RGB;
    unsigned char pixels[12];
    memset(pixels, 0, sizeof(pixels));
    if (!png_image_finish_read(&image, 0, pixels, 0, 0)) {
        png_image_free(&image);
        return -1;
    }
    png_image_free(&image);
    if (memcmp(pixels, expect, sizeof(expect)) != 0) {
        return -1;
    }
    return 0;
}

int main(void) {
    static unsigned char png_data[PNG_TEST_CAP];
    unsigned long len = 0;
    char line[96];
    oa_snprintf(line, sizeof(line), "[png-test] libpng %s\n",
                PNG_LIBPNG_VER_STRING);
    oa_puts(line);
    if (encode_png(png_data, sizeof(png_data), &len) != 0) {
        oa_puts("[png-test] encode failed\n");
        return 1;
    }
    if (decode_png(png_data, len) != 0) {
        oa_puts("[png-test] decode failed\n");
        return 1;
    }
    oa_snprintf(line, sizeof(line), "[png-test] encoded bytes=%d decoded=2x2\n",
                (int)len);
    oa_puts(line);
    oa_puts("[png-test] ok\n");
    return 0;
}
