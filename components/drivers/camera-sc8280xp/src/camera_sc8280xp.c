/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP HI846 camera driver (camera.v1).  Brings up CAMCC, rails, sensor
 * and CSIPHY3/CSID3/VFE3, then captures 1280x720 packed RAW10 frames into an
 * APPS SMMU-mapped DMA buffer.
 */

#include "cam_internal.h"
#include "camera_ops.h"

#include <string.h>

enum {
    CAM_STAGE_BOOT = 0,
    CAM_STAGE_I2C,
    CAM_STAGE_POWER,
    CAM_STAGE_SENSOR_ID,
    CAM_STAGE_SENSOR_CFG,
    CAM_STAGE_DPHY,
    CAM_STAGE_DMA,
    CAM_STAGE_STREAMING,
    CAM_STAGE_FAILED,
};

static struct {
    unsigned ready;
    unsigned sensor_ok;
    unsigned capture_ok;
    unsigned stage;
    uint32_t chip_id;
    unsigned frames;
    unsigned mean_y;
    char stage_name[40];
    char last_error[48];
} g_cam;

void cam_stage(unsigned stage, const char *name) {
    g_cam.stage = stage;
    if (name) {
        strncpy(g_cam.stage_name, name, sizeof(g_cam.stage_name) - 1);
        g_cam.stage_name[sizeof(g_cam.stage_name) - 1] = 0;
    }
}

void cam_set_error(const char *text) {
    if (text) {
        strncpy(g_cam.last_error, text, sizeof(g_cam.last_error) - 1);
        g_cam.last_error[sizeof(g_cam.last_error) - 1] = 0;
    }
}

void cam_set_sensor_ok(unsigned ok) { g_cam.sensor_ok = ok ? 1u : 0u; }
void cam_set_capture_ok(unsigned ok) { g_cam.capture_ok = ok ? 1u : 0u; }
void cam_set_chip_id(unsigned id) { g_cam.chip_id = id; }
void cam_set_frames(unsigned frames) { g_cam.frames = frames; }
void cam_set_mean_y(unsigned mean) { g_cam.mean_y = mean; }

static void cam_fail(unsigned stage, const char *name, const char *error) {
    cam_stage(stage, name);
    cam_set_error(error);
    cam_log("[camera] failed at %s: %s\n", name, error);
}

static int camera_init_impl(void) {
    memset(&g_cam, 0, sizeof(g_cam));
    cam_stage(CAM_STAGE_BOOT, "boot");
    if (cam_hw_map() != 0) {
        cam_fail(CAM_STAGE_FAILED, "failed-map", "MMIO map failed");
        return -1;
    }
    (void)cam_i2c_init();
    cam_stage(CAM_STAGE_I2C, "i2c");
    (void)cam_rails_init();
    if (camcc_init() != 0) {
        cam_set_error("CAMCC bring-up failed");
        cam_log("[camera] CAMCC bring-up incomplete\n");
    }
    cam_stage(CAM_STAGE_POWER, "sensor-power");
    (void)hi846_power_on();
    int sensor_ok = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (hi846_identify()) {
            sensor_ok = 1;
            break;
        }
        cam_log("[camera] sensor identify %d/5 id=%04x\n", attempt + 1,
                hi846_chip_id());
        (void)hi846_power_on();
        cam_delay_us(500000);
    }
    cam_set_chip_id(hi846_chip_id());
    cam_set_sensor_ok((unsigned)sensor_ok);
    if (!sensor_ok) {
        cam_fail(CAM_STAGE_FAILED, "failed-sensor", "HI846 not detected");
        return -1;
    }
    cam_stage(CAM_STAGE_SENSOR_ID, "sensor-id");
    if (hi846_init() != 0) {
        cam_fail(CAM_STAGE_FAILED, "failed-sensor-cfg", "sensor init failed");
        return -1;
    }
    cam_stage(CAM_STAGE_SENSOR_CFG, "sensor-cfg");
    if (camss_csiphy3_init(HI846_LINK_FREQ) != 0) {
        cam_fail(CAM_STAGE_FAILED, "failed-dphy", "CSIPHY3 init failed");
        return -1;
    }
    cam_stage(CAM_STAGE_DPHY, "dphy");
    if (camss_csid3_init() != 0 || camss_vfe3_init() != 0) {
        cam_fail(CAM_STAGE_FAILED, "failed-csid-vfe",
                 "CSID3/VFE3 init failed");
        return -1;
    }
    if (cam_smmu_acquire(CAMERA_FRAME_BYTES) != 0) {
        cam_fail(CAM_STAGE_FAILED, "failed-dma", "SMMU frame map failed");
        return -1;
    }
    cam_stage(CAM_STAGE_DMA, "dma");
    camss_vfe3_arm(cam_smmu_frame_iova(), CAMERA_RAW10_STRIDE,
                   CAMERA_HEIGHT);
    camss_csid3_rdi_enable();
    if (hi846_stream(1) != 0 ||
        !camss_vfe3_wait_frame(500)) {
        cam_log("[camera] boot frame verify failed\n");
    } else {
        cam_stage(CAM_STAGE_STREAMING, "streaming");
        cam_set_capture_ok(1);
    }
    (void)hi846_stream(0);
    g_cam.ready = 1;
    cam_log("[camera] ready sensor=1 capture=%u chip=%04x\n",
            g_cam.capture_ok, g_cam.chip_id);
    return 0;
}

static int camera_set_streaming_impl(unsigned int enable) {
    if (!g_cam.ready) {
        return -1;
    }
    if (enable) {
        camss_vfe3_arm(cam_smmu_frame_iova(), CAMERA_RAW10_STRIDE,
                       CAMERA_HEIGHT);
    }
    return hi846_stream(enable ? 1 : 0);
}

static uint32_t raw10_mean(const uint8_t *raw) {
    uint64_t sum = 0;
    unsigned n = 0;
    const unsigned total = CAMERA_WIDTH * CAMERA_HEIGHT;
    for (unsigned p = 0; p < total; p += 97u) {
        unsigned row = p / CAMERA_WIDTH;
        unsigned col = p % CAMERA_WIDTH;
        const uint8_t *r = raw + (size_t)row * CAMERA_RAW10_STRIDE;
        unsigned base = (col >> 2) * 5u;
        unsigned sub = col & 3u;
        unsigned hi = r[base + sub];
        unsigned lo = (r[base + 4] >> (sub * 2u)) & 3u;
        sum += (hi << 2) | lo;
        n++;
    }
    return n ? (uint32_t)(sum / n) : 0;
}

static int camera_capture_raw10_impl(unsigned char *dst, unsigned int cap) {
    if (!g_cam.ready || !dst || cap < CAMERA_FRAME_BYTES) {
        return -22;
    }
    camss_vfe3_arm(cam_smmu_frame_iova(), CAMERA_RAW10_STRIDE, CAMERA_HEIGHT);
    if (hi846_stream(1) != 0) {
        cam_set_error("sensor stream on failed");
        return -5;
    }
    int ok = camss_vfe3_wait_frame(500);
    (void)hi846_stream(0);
    if (!ok) {
        cam_set_error("VFE frame timeout");
        return -5;
    }
    void *frame = cam_smmu_frame_va();
    if (!frame) {
        return -5;
    }
    memcpy(dst, frame, CAMERA_FRAME_BYTES);
    g_cam.capture_ok = 1;
    g_cam.frames++;
    g_cam.mean_y = raw10_mean(dst);
    cam_stage(CAM_STAGE_STREAMING, "streaming");
    return (int)CAMERA_FRAME_BYTES;
}

static int camera_set_param_impl(unsigned int param, unsigned int value) {
    if (!g_cam.ready) {
        return -19;
    }
    switch (param) {
    case CAMERA_PARAM_EXPOSURE_LINES:
        return hi846_set_exposure_lines(value) == 0 ? 0 : -1;
    case CAMERA_PARAM_ANALOG_GAIN:
        return hi846_set_gain(value) == 0 ? 0 : -1;
    case CAMERA_PARAM_TEST_PATTERN:
        return hi846_set_test_pattern(value ? 1 : 0) == 0 ? 0 : -1;
    default:
        return -22;
    }
}

static int camera_get_status_impl(camera_status_t *out) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->ready = g_cam.ready;
    out->sensor_ok = g_cam.sensor_ok;
    out->capture_ok = g_cam.capture_ok;
    out->stage = g_cam.stage;
    out->chip_id = g_cam.chip_id;
    out->width = CAMERA_WIDTH;
    out->height = CAMERA_HEIGHT;
    out->stride = CAMERA_RAW10_STRIDE;
    out->frame_bytes = CAMERA_FRAME_BYTES;
    out->mean_y = g_cam.mean_y;
    out->bayer_order = 3u; /* GBRG */
    out->frames = g_cam.frames;
    out->error = g_cam.ready ? 0 : -1;
    strncpy(out->stage_name, g_cam.stage_name, sizeof(out->stage_name) - 1);
    strncpy(out->last_error, g_cam.last_error, sizeof(out->last_error) - 1);
    return 0;
}

const oa_camera_ops_t camera_sc8280xp_ops = {
    .init = camera_init_impl,
    .get_status = camera_get_status_impl,
    .set_streaming = camera_set_streaming_impl,
    .capture_raw10 = camera_capture_raw10_impl,
    .set_param = camera_set_param_impl,
};

#ifndef OA_CAMERA_OPS_ONLY
int camera_init(void) { return camera_init_impl(); }
int camera_get_status(camera_status_t *out) {
    return camera_get_status_impl(out);
}
int camera_set_streaming(unsigned int enable) {
    return camera_set_streaming_impl(enable);
}
int camera_capture_raw10(unsigned char *dst, unsigned int cap) {
    return camera_capture_raw10_impl(dst, cap);
}
int camera_set_param(unsigned int param, unsigned int value) {
    return camera_set_param_impl(param, value);
}
#endif /* OA_CAMERA_OPS_ONLY */
