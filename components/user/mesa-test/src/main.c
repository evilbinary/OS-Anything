/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Mesa freedreno/msm winsys smoke test:
 *   open DRM node -> fd_device_new -> fd_pipe_new -> fd_bo_new -> mmap
 */

#include <string.h>

#include "oa_mesa.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

static char g_log[16384];
static unsigned long g_log_len;

static void log_line(const char *text) {
    if (text && *text) {
        (void)mk_console_write(text, strlen(text));
        (void)mk_console_write("\n", 1);
    }
    while (text && *text && g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = *text++;
    }
    if (g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = '\n';
    }
    g_log[g_log_len] = 0;
}

static void append_line(const char *text) {
    while (text && *text && g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = *text++;
    }
    if (g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = '\n';
    }
    g_log[g_log_len] = 0;
}

static void flush_log(void) {
    long fd = fs_open("/tmp/RESULT.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, g_log, g_log_len);
        (void)fs_close(fd);
    }
}

static const char *ok_text(int ok) {
    return ok ? "ok" : "failed";
}

static void offscreen_stage(int stage) {
    char buf[64];
    oa_snprintf(buf, sizeof(buf), "mesa offscreen stage=%d", stage);
    append_line(buf);
    flush_log();
}

int main(void) {
    char buf[256];

    oa_mesa_set_trace(offscreen_stage);
    oa_mesa_winsys_probe_t probe;
    int rc = oa_mesa_winsys_probe(&probe);
    int winsys_ok = rc == 0 && probe.dev_ok && probe.pipe_ok && probe.param_ok &&
                    probe.bo_ok && probe.map_ok && probe.magic == 0x1234abcdU;
    oa_snprintf(buf, sizeof(buf),
                "mesa %s rc=%d open=%d ver=%d.%d dev=%d pipe=%d param=%d "
                "bo=%d map=%d gpu=%llu chip=0x%llx gmem=0x%llx magic=0x%x",
                ok_text(winsys_ok), rc, probe.open_fd, 1, probe.version_minor,
                probe.dev_ok, probe.pipe_ok, probe.param_ok, probe.bo_ok,
                probe.map_ok, probe.gpu_id, probe.chip_id, probe.gmem,
                probe.magic);
    log_line(buf);

    oa_mesa_offscreen_result_t off;
    int off_rc = oa_mesa_offscreen_clear(&off, offscreen_stage);
    {
        extern char oa_drm_msm_dump_buf[];
        extern unsigned int oa_drm_msm_dump_len;
        long ifd = fs_open("/tmp/IB.TXT",
                           FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
        if (ifd >= 0) {
            if (oa_drm_msm_dump_len) {
                (void)fs_write(ifd, oa_drm_msm_dump_buf,
                               oa_drm_msm_dump_len);
            }
            (void)fs_close(ifd);
        }
    }
    {
        static unsigned char image[64 * 64 * 4];
        if (oa_mesa_last_image(image, sizeof(image)) == 0) {
            static const char hdr[] = "P6\n64 64\n255\n";
            long pfd = fs_open("/tmp/RENDER.PPM",
                               FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
            if (pfd >= 0) {
                (void)fs_write(pfd, hdr, sizeof(hdr) - 1);
                for (unsigned y = 0; y < 64; y++) {
                    unsigned char row[64 * 3];
                    for (unsigned x = 0; x < 64; x++) {
                        const unsigned char *p =
                            image + (y * 64 + x) * 4;
                        row[x * 3 + 0] = p[0];
                        row[x * 3 + 1] = p[1];
                        row[x * 3 + 2] = p[2];
                    }
                    (void)fs_write(pfd, row, sizeof(row));
                }
                (void)fs_close(pfd);
            }
            long rfd = fs_open("/tmp/RENDER.RGBA",
                               FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
            if (rfd >= 0) {
                (void)fs_write(rfd, image, sizeof(image));
                (void)fs_close(rfd);
            }
        }
    }
    int tri_ok = off.draw_ok &&
                 off.tri_pixel[0] >= 250 && off.tri_pixel[1] <= 5 &&
                 off.tri_pixel[2] <= 5 && off.tri_pixel[3] >= 250 &&
                 off.tri_corner[0] >= 250 && off.tri_corner[1] <= 5 &&
                 off.tri_corner[2] <= 5 && off.tri_corner[3] >= 250;
    int off_ok = off_rc == 0 && off.screen_ok && off.context_ok &&
                 off.resource_ok && off.clear_ok && off.read_ok &&
                 off.pixel[0] >= 62 && off.pixel[0] <= 66 &&
                 off.pixel[1] >= 126 && off.pixel[1] <= 130 &&
                 off.pixel[2] >= 189 && off.pixel[2] <= 193 &&
                 off.pixel[3] == 255 && tri_ok;
    oa_snprintf(buf, sizeof(buf),
                "mesa offscreen %s rc=%d screen=%d ctx=%d tex=%d clear=%d "
                "read=%d pixel=%02x%02x%02x%02x stride=%u draw=%d "
                "tri=%02x%02x%02x%02x corner=%02x%02x%02x%02x",
                ok_text(off_ok), off_rc, off.screen_ok, off.context_ok,
                off.resource_ok, off.clear_ok, off.read_ok, off.pixel[0],
                off.pixel[1], off.pixel[2], off.pixel[3], off.stride,
                off.draw_ok, off.tri_pixel[0], off.tri_pixel[1],
                off.tri_pixel[2], off.tri_pixel[3], off.tri_corner[0],
                off.tri_corner[1], off.tri_corner[2], off.tri_corner[3]);
    log_line(buf);
    oa_snprintf(buf, sizeof(buf),
                "mesa debug fault=%llx/%llx status=%llx/%llx",
                off.fault_pre, off.fault_post, off.status_pre,
                off.status_post);
    log_line(buf);
    for (unsigned i = 0; i < 64; i += 8) {
        oa_snprintf(buf, sizeof(buf),
                    "mesa dbg pre%d: %x %x %x %x %x %x %x %x", i,
                    (unsigned)off.dbg_pre[i], (unsigned)off.dbg_pre[i + 1],
                    (unsigned)off.dbg_pre[i + 2], (unsigned)off.dbg_pre[i + 3],
                    (unsigned)off.dbg_pre[i + 4], (unsigned)off.dbg_pre[i + 5],
                    (unsigned)off.dbg_pre[i + 6], (unsigned)off.dbg_pre[i + 7]);
        log_line(buf);
        oa_snprintf(buf, sizeof(buf),
                    "mesa dbg post%d: %x %x %x %x %x %x %x %x", i,
                    (unsigned)off.dbg_post[i], (unsigned)off.dbg_post[i + 1],
                    (unsigned)off.dbg_post[i + 2], (unsigned)off.dbg_post[i + 3],
                    (unsigned)off.dbg_post[i + 4], (unsigned)off.dbg_post[i + 5],
                    (unsigned)off.dbg_post[i + 6], (unsigned)off.dbg_post[i + 7]);
        log_line(buf);
    }
    flush_log();
    return winsys_ok && off_ok ? 0 : 1;
}
