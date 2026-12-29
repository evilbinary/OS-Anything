/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * HI846 camera smoke test: captures one RAW10 frame, computes basic sanity
 * statistics, writes a 640x360 PPM preview (simple 2x2 GBRG demosaic) and
 * records the result in /fat/CAMERA_TEST.TXT.
 */

#include "camera.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

#include <string.h>

static uint8_t g_line[640u * 3u];

static void test_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write_async(text, strlen(text));
    }
}

static unsigned raw10_at(const uint8_t *raw, unsigned row, unsigned col) {
    const uint8_t *r = raw + (size_t)row * CAMERA_RAW10_STRIDE;
    unsigned base = (col >> 2) * 5u;
    unsigned sub = col & 3u;
    unsigned hi = r[base + sub];
    unsigned lo = (r[base + 4] >> (sub * 2u)) & 3u;
    return (hi << 2) | lo;
}

static int write_ppm(const uint8_t *raw) {
    long fd = fs_open("/fat/CAMERA_TEST.PPM",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        return -1;
    }
    const char hdr[] = "P6\n640 360\n255\n";
    (void)fs_write(fd, hdr, sizeof(hdr) - 1);
    for (unsigned y = 0; y < 360u; y++) {
        for (unsigned x = 0; x < 640u; x++) {
            unsigned y0 = y * 2u, x0 = x * 2u;
            unsigned g0 = raw10_at(raw, y0, x0);
            unsigned b = raw10_at(raw, y0, x0 + 1u);
            unsigned r = raw10_at(raw, y0 + 1u, x0);
            unsigned g1 = raw10_at(raw, y0 + 1u, x0 + 1u);
            unsigned g = (g0 + g1) / 2u;
            g_line[3 * x] = (uint8_t)(r >> 2);
            g_line[3 * x + 1] = (uint8_t)(g >> 2);
            g_line[3 * x + 2] = (uint8_t)(b >> 2);
        }
        (void)fs_write(fd, g_line, sizeof(g_line));
    }
    (void)fs_close(fd);
    return 0;
}

static void frame_stats(const uint8_t *raw, unsigned *mean, unsigned *vmin,
                        unsigned *vmax) {
    uint64_t sum = 0;
    unsigned n = 0, mn = 1023, mx = 0;
    const unsigned total = CAMERA_WIDTH * CAMERA_HEIGHT;
    for (unsigned p = 0; p < total; p += 53u) {
        unsigned row = p / CAMERA_WIDTH;
        unsigned col = p % CAMERA_WIDTH;
        unsigned v = raw10_at(raw, row, col);
        sum += v;
        n++;
        if (v < mn) {
            mn = v;
        }
        if (v > mx) {
            mx = v;
        }
    }
    *mean = n ? (unsigned)(sum / n) : 0;
    *vmin = mn;
    *vmax = mx;
}

int main(void) {
    char line[320];
    camera_status_t st;
    memset(&st, 0, sizeof(st));
    /* The legacy data window only has 1 MiB above 0x48500000; place the
     * 1280x720 RAW10 frame in the mmap region instead of .bss. */
    long frame_map = mk_mmap(0, CAMERA_FRAME_BYTES,
                             OA_PROT_READ | OA_PROT_WRITE, 0, -1, 0);
    uint8_t *frame = frame_map > 0 ? (uint8_t *)(uintptr_t)frame_map : 0;
    int ok = frame && camera_init() == 0;
    int cap_rc = -1;
    unsigned mean = 0, vmin = 0, vmax = 0;
    if (ok) {
        memset(frame, 0, CAMERA_FRAME_BYTES);
        cap_rc = camera_capture_raw10(frame, CAMERA_FRAME_BYTES);
        if (cap_rc < 0) {
            ok = 0;
        } else {
            frame_stats(frame, &mean, &vmin, &vmax);
            if (vmax <= vmin + 4u) {
                (void)camera_set_param(CAMERA_PARAM_TEST_PATTERN, 1);
                cap_rc = camera_capture_raw10(frame, CAMERA_FRAME_BYTES);
                (void)camera_set_param(CAMERA_PARAM_TEST_PATTERN, 0);
                if (cap_rc < 0) {
                    ok = 0;
                } else {
                    frame_stats(frame, &mean, &vmin, &vmax);
                }
            }
        }
    }
    (void)camera_get_status(&st);
    int ppm_rc = ok ? write_ppm(frame) : -1;
    if (ok && (cap_rc != (int)CAMERA_FRAME_BYTES || vmax <= vmin ||
               st.chip_id != 0x0846u)) {
        ok = 0;
    }
    oa_snprintf(line, sizeof(line),
                "[camera-test] %s ready=%u sensor=%u capture=%u chip=%04x "
                "stage=%u/%s cap_rc=%d mean=%u min=%u max=%u ppm=%d "
                "bytes=%u err=%s",
                ok ? "ok" : "failed", st.ready, st.sensor_ok, st.capture_ok,
                st.chip_id, st.stage, st.stage_name, cap_rc, mean, vmin, vmax,
                ppm_rc, st.frame_bytes, st.last_error);
    test_log(line);
    test_log("\n");
    long fd = fs_open("/fat/CAMERA_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_write(fd, "\n", 1);
        (void)fs_close(fd);
    }
    if (frame_map > 0) {
        (void)mk_munmap((long)frame_map, CAMERA_FRAME_BYTES);
    }
    return ok ? 0 : 1;
}
