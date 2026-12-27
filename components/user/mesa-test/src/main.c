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

static char g_log[8192];
static unsigned long g_log_len;

static void log_line(const char *text) {
    while (text && *text && g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = *text++;
    }
    if (g_log_len + 1 < sizeof(g_log)) {
        g_log[g_log_len++] = '\n';
    }
    g_log[g_log_len] = 0;
}

static void flush_log(void) {
    long fd = fs_open("/fat/MESA.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, g_log, g_log_len);
        (void)fs_close(fd);
    }
}

static const char *ok_text(int ok) {
    return ok ? "ok" : "failed";
}

int main(void) {
    char buf[256];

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
    int off_rc = oa_mesa_offscreen_clear(&off, NULL);
    int off_ok = off_rc == 0 && off.screen_ok && off.context_ok &&
                 off.resource_ok && off.clear_ok && off.read_ok &&
                 off.pixel[0] >= 62 && off.pixel[0] <= 66 &&
                 off.pixel[1] >= 126 && off.pixel[1] <= 130 &&
                 off.pixel[2] >= 189 && off.pixel[2] <= 193 &&
                 off.pixel[3] == 255;
    oa_snprintf(buf, sizeof(buf),
                "mesa offscreen %s rc=%d screen=%d ctx=%d tex=%d clear=%d "
                "read=%d pixel=%02x%02x%02x%02x stride=%u",
                ok_text(off_ok), off_rc, off.screen_ok, off.context_ok,
                off.resource_ok, off.clear_ok, off.read_ok, off.pixel[0],
                off.pixel[1], off.pixel[2], off.pixel[3], off.stride);
    log_line(buf);
    flush_log();
    return winsys_ok && off_ok ? 0 : 1;
}
