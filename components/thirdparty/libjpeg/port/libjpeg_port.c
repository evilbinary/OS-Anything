/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * libjpeg 6b identity marker and freestanding memory manager.  The upstream
 * memory manager (jmemansi.c) needs tmpfile/tmpnam/freopen on the host;
 * EL0 uses plain malloc/free and never needs temporary backing files.
 */

#include <stdlib.h>

#include "jpeglib.h"
#include "jmemsys.h"

const char *oa_jpeg_version(void) {
    return "6b";
}

void *jpeg_get_small(j_common_ptr cinfo, size_t sizeofobject) {
    (void)cinfo;
    return malloc(sizeofobject);
}

void jpeg_free_small(j_common_ptr cinfo, void *object, size_t sizeofobject) {
    (void)cinfo;
    (void)sizeofobject;
    free(object);
}

void *jpeg_get_large(j_common_ptr cinfo, size_t sizeofobject) {
    (void)cinfo;
    return malloc(sizeofobject);
}

void jpeg_free_large(j_common_ptr cinfo, void *object, size_t sizeofobject) {
    (void)cinfo;
    (void)sizeofobject;
    free(object);
}

long jpeg_mem_available(j_common_ptr cinfo, long min_bytes_needed,
                        long max_bytes_needed, long already_allocated) {
    (void)cinfo;
    (void)min_bytes_needed;
    (void)already_allocated;
    return max_bytes_needed;
}

void jpeg_open_backing_store(j_common_ptr cinfo, backing_store_ptr info,
                             long total_bytes_needed) {
    (void)info;
    (void)total_bytes_needed;
    if (cinfo && cinfo->err && cinfo->err->error_exit) {
        cinfo->err->error_exit(cinfo);
    }
}

long jpeg_mem_init(j_common_ptr cinfo) {
    (void)cinfo;
    return 0;
}

void jpeg_mem_term(j_common_ptr cinfo) {
    (void)cinfo;
}
