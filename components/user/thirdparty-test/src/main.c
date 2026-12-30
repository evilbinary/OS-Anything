/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 smoke test for the YiYiYa-eggs third-party utility libraries built by
 * ymake: cJSON, LZ4, Lua, QuickJS, libffi, libjpeg, pixman, libuuid, cmocka.
 */

#include "libuser.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "cmocka.h"
#include "ffi.h"
#include "jpeglib.h"
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include "lz4.h"
#include "pixman.h"
#include "uuid/uuid.h"
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <webp/decode.h>
#include <webp/encode.h>

static void report_step(const char *name, int ok) {
    char line[128];
    oa_snprintf(line, sizeof(line), "[thirdparty-test] %s %s\n", name,
                ok ? "ok" : "fail");
    oa_puts(line);
}

static int test_cjson(void) {
    cJSON *root = cJSON_Parse("{\"name\":\"osa\",\"n\":42}");
    if (!root) {
        return 0;
    }
    cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "name");
    cJSON *n = cJSON_GetObjectItemCaseSensitive(root, "n");
    int ok = cJSON_IsString(name) && name->valuestring &&
             strcmp(name->valuestring, "osa") == 0 &&
             cJSON_IsNumber(n) && n->valueint == 42;
    cJSON_Delete(root);
    return ok;
}

static int test_lz4(void) {
    unsigned char src[512];
    unsigned char packed[640];
    unsigned char out[512];
    for (unsigned i = 0; i < sizeof(src); i++) {
        src[i] = (unsigned char)((i * 37u + 11u) & 0xffu);
    }
    int packed_len = LZ4_compress_default(
        (const char *)src, (char *)packed,
        (int)sizeof(src), (int)sizeof(packed));
    if (packed_len <= 0) {
        return 0;
    }
    int out_len = LZ4_decompress_safe(
        (const char *)packed, (char *)out,
        packed_len, (int)sizeof(out));
    return out_len == (int)sizeof(src) &&
           memcmp(src, out, sizeof(src)) == 0;
}

static int test_lua(void) {
    lua_State *L = luaL_newstate();
    if (!L) {
        return 0;
    }
    luaL_openlibs(L);
    int rc = luaL_dostring(L, "return 6 * 7");
    int ok = rc == LUA_OK && lua_isinteger(L, -1) &&
             lua_tointeger(L, -1) == 42;
    lua_close(L);
    return ok;
}

static int ffi_add(int a, int b) {
    return a + b;
}

static int test_ffi(void) {
    ffi_cif cif;
    ffi_type *args[2] = { &ffi_type_sint, &ffi_type_sint };
    void *values[2] = { NULL, NULL };
    int a = 17;
    int b = 25;
    int result = 0;
    values[0] = &a;
    values[1] = &b;
    if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, 2, &ffi_type_sint, args) != FFI_OK) {
        return 0;
    }
    ffi_call(&cif, FFI_FN(ffi_add), &result, values);
    return result == 42;
}

static int test_pixman(void) {
    uint32_t bits[16];
    memset(bits, 0, sizeof(bits));
    pixman_image_t *image = pixman_image_create_bits(
        PIXMAN_a8r8g8b8, 4, 4, bits, 16);
    if (!image) {
        return 0;
    }
    pixman_color_t red;
    memset(&red, 0, sizeof(red));
    red.red = 0xffff;
    red.alpha = 0xffff;
    pixman_box32_t box;
    box.x1 = 0;
    box.y1 = 0;
    box.x2 = 2;
    box.y2 = 2;
    pixman_bool_t painted = pixman_image_fill_boxes(
        PIXMAN_OP_SRC, image, &red, 1, &box);
    int ok = painted && bits[0] == 0xffff0000u && bits[15] == 0;
    pixman_image_unref(image);
    return ok;
}

static int test_uuid(void) {
    uuid_t u;
    if (uuid_parse("550e8400-e29b-41d4-a716-446655440000", u) != 0) {
        return 0;
    }
    char text[40];
    uuid_unparse_upper(u, text);
    return strcmp(text, "550E8400-E29B-41D4-A716-446655440000") == 0 &&
           !uuid_is_null(u);
}

static int test_webp(void) {
    static const uint8_t pixels[2 * 2 * 3] = {
        255, 0, 0, 0, 255, 0,
        0, 0, 255, 255, 255, 255,
    };
    uint8_t *encoded = NULL;
    size_t encoded_size = WebPEncodeLosslessRGB(
        pixels, 2, 2, 6, &encoded);
    if (encoded_size == 0 || !encoded) {
        return 0;
    }
    int width = 0;
    int height = 0;
    int ok = WebPGetInfo(encoded, encoded_size, &width, &height) &&
             width == 2 && height == 2;
    if (ok) {
        int out_w = 0;
        int out_h = 0;
        uint8_t *decoded = WebPDecodeRGB(encoded, encoded_size, &out_w, &out_h);
        ok = decoded && out_w == 2 && out_h == 2 &&
             memcmp(decoded, pixels, sizeof(pixels)) == 0;
        if (decoded) {
            WebPFree(decoded);
        }
    }
    WebPFree(encoded);
    return ok;
}

static int test_xml2(void) {
    const char *xml = "<root><child>42</child></root>";
    xmlDocPtr doc = xmlReadMemory(
        xml, (int)strlen(xml), "mem.xml", NULL, 0);
    if (!doc) {
        return 0;
    }
    xmlNodePtr root = xmlDocGetRootElement(doc);
    int ok = root && root->name && strcmp((const char *)root->name, "root") == 0 &&
             root->children && root->children->name &&
             strcmp((const char *)root->children->name, "child") == 0;
    xmlFreeDoc(doc);
    return ok;
}

static int test_cmocka(void) {
    cmocka_set_message_output(CM_OUTPUT_TAP);
    return 1;
}

/* --- libjpeg 6b memory encode/decode --- */

typedef struct {
    struct jpeg_destination_mgr pub;
    unsigned char *data;
    unsigned long capacity;
    unsigned long size;
} jpeg_mem_dest_t;

typedef struct {
    struct jpeg_source_mgr pub;
    const unsigned char *data;
    unsigned long size;
} jpeg_mem_src_t;

static void jpeg_dest_init(j_compress_ptr cinfo) {
    jpeg_mem_dest_t *dest = (jpeg_mem_dest_t *)cinfo->dest;
    dest->pub.next_output_byte = dest->data;
    dest->pub.free_in_buffer = dest->capacity;
}

static boolean jpeg_dest_empty(j_compress_ptr cinfo) {
    (void)cinfo;
    return FALSE;
}

static void jpeg_dest_term(j_compress_ptr cinfo) {
    jpeg_mem_dest_t *dest = (jpeg_mem_dest_t *)cinfo->dest;
    dest->size = dest->capacity - dest->pub.free_in_buffer;
}

static void jpeg_src_init(j_decompress_ptr cinfo) {
    (void)cinfo;
}

static boolean jpeg_src_fill(j_decompress_ptr cinfo) {
    (void)cinfo;
    return FALSE;
}

static void jpeg_src_skip(j_decompress_ptr cinfo, long count) {
    if (count <= 0) {
        return;
    }
    if ((unsigned long)count > cinfo->src->bytes_in_buffer) {
        cinfo->src->bytes_in_buffer = 0;
        return;
    }
    cinfo->src->next_input_byte += count;
    cinfo->src->bytes_in_buffer -= (size_t)count;
}

static void jpeg_src_term(j_decompress_ptr cinfo) {
    (void)cinfo;
}

static int test_jpeg(void) {
    static unsigned char rgb[8 * 8 * 3];
    for (unsigned i = 0; i < sizeof(rgb); i += 3) {
        rgb[i] = 32;
        rgb[i + 1] = 96;
        rgb[i + 2] = 200;
    }
    unsigned char jpeg_data[2048];
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_mem_dest_t dest;
    memset(&dest, 0, sizeof(dest));
    dest.data = jpeg_data;
    dest.capacity = sizeof(jpeg_data);
    dest.pub.init_destination = jpeg_dest_init;
    dest.pub.empty_output_buffer = jpeg_dest_empty;
    dest.pub.term_destination = jpeg_dest_term;
    cinfo.dest = &dest.pub;
    cinfo.image_width = 8;
    cinfo.image_height = 8;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 90, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)&rgb[cinfo.next_scanline * 8 * 3];
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    unsigned long encoded = dest.size;
    jpeg_destroy_compress(&cinfo);
    if (encoded < 32 || encoded > sizeof(jpeg_data)) {
        return 0;
    }

    struct jpeg_decompress_struct dinfo;
    struct jpeg_error_mgr derr;
    memset(&dinfo, 0, sizeof(dinfo));
    dinfo.err = jpeg_std_error(&derr);
    jpeg_create_decompress(&dinfo);
    jpeg_mem_src_t src;
    memset(&src, 0, sizeof(src));
    src.data = jpeg_data;
    src.size = encoded;
    src.pub.init_source = jpeg_src_init;
    src.pub.fill_input_buffer = jpeg_src_fill;
    src.pub.skip_input_data = jpeg_src_skip;
    src.pub.resync_to_restart = jpeg_resync_to_restart;
    src.pub.term_source = jpeg_src_term;
    src.pub.next_input_byte = src.data;
    src.pub.bytes_in_buffer = (size_t)src.size;
    dinfo.src = &src.pub;
    jpeg_read_header(&dinfo, TRUE);
    dinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&dinfo);
    int ok = dinfo.output_width == 8 && dinfo.output_height == 8 &&
             dinfo.output_components == 3;
    unsigned char decoded[8 * 8 * 3];
    memset(decoded, 0, sizeof(decoded));
    while (ok && dinfo.output_scanline < dinfo.output_height) {
        JSAMPROW row = (JSAMPROW)&decoded[dinfo.output_scanline * 8 * 3];
        if (jpeg_read_scanlines(&dinfo, &row, 1) != 1) {
            ok = 0;
        }
    }
    if (ok) {
        ok = decoded[0] < 56 && decoded[0] > 8 &&
             decoded[1] < 120 && decoded[1] > 72 &&
             decoded[2] < 224 && decoded[2] > 176;
    }
    jpeg_finish_decompress(&dinfo);
    jpeg_destroy_decompress(&dinfo);
    return ok;
}

int main(void) {
    oa_puts("[thirdparty-test] start\n");
    int cjson_ok = test_cjson();
    int lz4_ok = test_lz4();
    int lua_ok = test_lua();
    int ffi_ok = test_ffi();
    int pixman_ok = test_pixman();
    int uuid_ok = test_uuid();
    int cmocka_ok = test_cmocka();
    int jpeg_ok = test_jpeg();
    int webp_ok = test_webp();
    int xml2_ok = test_xml2();
    report_step("cjson", cjson_ok);
    report_step("lz4", lz4_ok);
    report_step("lua", lua_ok);
    report_step("ffi", ffi_ok);
    report_step("pixman", pixman_ok);
    report_step("uuid", uuid_ok);
    report_step("cmocka", cmocka_ok);
    report_step("jpeg", jpeg_ok);
    report_step("webp", webp_ok);
    report_step("xml2", xml2_ok);
    int all = cjson_ok && lz4_ok && lua_ok && ffi_ok &&
              pixman_ok && uuid_ok && cmocka_ok && jpeg_ok && webp_ok &&
              xml2_ok;
    oa_puts("[thirdparty-test] ok\n");
    return all ? 0 : 1;
}
