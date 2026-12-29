/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP HI846 + CAMSS (CSIPHY3/CSID3/VFE3) camera driver internals.
 */

#ifndef OA_CAM_INTERNAL_H
#define OA_CAM_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "camera.h"
#include "libuser.h"
#include "mk.h"

#define CAM_SID 0x2060u
#define CAM_SMR_MASK 0x4e0u
#define CAM_IOVA_BASE 0x10000000ULL
#define CAM_SLOTS 1u

#define HI846_WIDTH 1280u
#define HI846_HEIGHT 720u
#define HI846_STRIDE_RAW10 (HI846_WIDTH * 10u / 8u)
#define HI846_FRAME_BYTES (HI846_STRIDE_RAW10 * HI846_HEIGHT)
#define HI846_VTS 842u
#define HI846_CHIP_ID 0x0846u
#define HI846_LINK_FREQ 180000000u
#define HI846_I2C_ADDR 0x20u
#define HI846_RESET_GPIO 15u

void cam_log(const char *format, ...);
uint64_t cam_now_ms(void);
void cam_delay_us(uint32_t us);
void cam_stage(unsigned stage, const char *name);
void cam_set_error(const char *text);
void cam_set_sensor_ok(unsigned ok);
void cam_set_capture_ok(unsigned ok);
void cam_set_chip_id(unsigned id);
void cam_set_frames(unsigned frames);
void cam_set_mean_y(unsigned mean);

int cam_hw_map(void);
extern uintptr_t g_camcc_va;
extern uintptr_t g_csiphy_va;
extern uintptr_t g_csid_va;
extern uintptr_t g_vfe_va;
extern uintptr_t g_gcc_va;
extern uintptr_t g_tlmm_va;
extern uintptr_t g_rsc_va;
extern uintptr_t g_cmddb_va;
extern uintptr_t g_smmu_va;

uint32_t cam_rd(uintptr_t base, uint32_t off);
void cam_wr(uintptr_t base, uint32_t off, uint32_t value);
void cam_mb(void);

/* TLMM GPIO helpers. */
void cam_gpio_input(unsigned pin, unsigned pull);
void cam_gpio_output(unsigned pin, int high);
void cam_gpio_release(unsigned pin, int released);
void cam_gpio_func(unsigned pin, unsigned func);
int cam_gpio_level(unsigned pin);

/* CAMCC / clocks / rails. */
int cam_rails_init(void);
int cam_rails_sensor_supplies(void);
void cam_rails_mclk_pin(void);
int camcc_init(void);

/* Sensor + I2C. */
int cam_i2c_init(void);
int cam_i2c_write16(uint8_t addr, uint16_t reg, uint16_t val);
int cam_i2c_write8(uint8_t addr, uint16_t reg, uint8_t val);
int cam_i2c_read8(uint8_t addr, uint16_t reg, uint8_t *val);
int hi846_power_on(void);
void hi846_power_off(void);
int hi846_identify(void);
int hi846_init(void);
int hi846_stream(int on);
int hi846_set_exposure_lines(uint32_t lines);
int hi846_set_gain(uint32_t gain);
int hi846_set_test_pattern(int on);
void hi846_dump_stream(void);
uint32_t hi846_chip_id(void);
int hi846_i2c_status(void);

/* CAMSS blocks. */
int camss_csiphy3_init(uint32_t link_freq);
int camss_csid3_init(void);
void camss_csid3_rdi_enable(void);
int camss_vfe3_init(void);
int camss_vfe3_wait_frame(uint32_t timeout_ms);
void camss_vfe3_arm(uint64_t iova, uint32_t stride, uint32_t height);

/* APPS SMMU frame buffer. */
int cam_smmu_acquire(uint32_t frame_bytes);
void *cam_smmu_frame_va(void);
uint64_t cam_smmu_frame_iova(void);
void cam_smmu_scan_faults(void);
void cam_smmu_dump_fault(void);

#endif /* OA_CAM_INTERNAL_H */
