/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP CAMSS/TLMM MMIO mapping and helpers.
 */

#include "cam_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CAMCC_PA 0x0ad00000ULL
#define CAMCC_SIZE 0x20000u
#define CSIPHY3_PA 0x0ac5c000ULL
#define CSIPHY3_SIZE 0x2000u
#define CSID3_PA 0x0ace4000ULL
#define CSID3_SIZE 0x1000u
#define VFE3_PA 0x0ace0000ULL
#define VFE3_SIZE 0x4000u
#define GCC_PA 0x00100000ULL
#define GCC_SIZE 0x00100000u
#define TLMM_PA 0x0f100000ULL
#define TLMM_SIZE 0x00300000u
#define RSC_PA 0x18220000ULL
#define RSC_SIZE 0x00010000u
#define CMDDB_PA 0x80860000ULL
#define CMDDB_SIZE 0x00020000u
#define SMMU_PA 0x15000000ULL
#define SMMU_SIZE 0x00100000u

uintptr_t g_camcc_va;
uintptr_t g_csiphy_va;
uintptr_t g_csid_va;
uintptr_t g_vfe_va;
uintptr_t g_gcc_va;
uintptr_t g_tlmm_va;
uintptr_t g_rsc_va;
uintptr_t g_cmddb_va;
uintptr_t g_smmu_va;

static inline uint64_t counter_value(void) {
    uint64_t value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline uint64_t counter_freq(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

uint64_t cam_now_ms(void) {
    uint64_t freq = counter_freq();
    if (freq) {
        return (counter_value() * 1000ULL) / freq;
    }
    long ms = mk_monotonic_ms();
    return ms > 0 ? (uint64_t)ms : 0;
}

void cam_delay_us(uint32_t us) {
    if (!us) {
        return;
    }
    if (us >= 1000u) {
        (void)mk_sleep_ticks((unsigned long)((us + 999u) / 1000u));
        return;
    }
    uint64_t freq = counter_freq();
    if (freq) {
        uint64_t ticks = (freq * (uint64_t)us) / 1000000ULL;
        if (!ticks) {
            ticks = 1;
        }
        uint64_t start = counter_value();
        while (counter_value() - start < ticks) {
            __asm__ volatile("nop");
        }
    }
}

void cam_log(const char *format, ...) {
    char line[256];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (n > 0) {
        if ((unsigned)n >= sizeof(line)) {
            n = (int)sizeof(line) - 1;
        }
        (void)mk_console_write_async(line, (unsigned long)n);
    }
}

uint32_t cam_rd(uintptr_t base, uint32_t off) {
    uint32_t value = *(volatile uint32_t *)(base + off);
    __asm__ volatile("dmb sy" ::: "memory");
    return value;
}

void cam_wr(uintptr_t base, uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(base + off) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

void cam_mb(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void *map_dev(uintptr_t pa, uint32_t size) {
    long va = mk_map_device((unsigned long)pa, (unsigned long)size);
    return va > 0 ? (void *)(uintptr_t)va : 0;
}

int cam_hw_map(void) {
    if (g_camcc_va) {
        return 0;
    }
    g_camcc_va = (uintptr_t)map_dev(CAMCC_PA, CAMCC_SIZE);
    g_csiphy_va = (uintptr_t)map_dev(CSIPHY3_PA, CSIPHY3_SIZE);
    g_csid_va = (uintptr_t)map_dev(CSID3_PA, CSID3_SIZE);
    g_vfe_va = (uintptr_t)map_dev(VFE3_PA, VFE3_SIZE);
    g_gcc_va = (uintptr_t)map_dev(GCC_PA, GCC_SIZE);
    g_tlmm_va = (uintptr_t)map_dev(TLMM_PA, TLMM_SIZE);
    g_rsc_va = (uintptr_t)map_dev(RSC_PA, RSC_SIZE);
    g_cmddb_va = (uintptr_t)map_dev(CMDDB_PA, CMDDB_SIZE);
    g_smmu_va = (uintptr_t)map_dev(SMMU_PA, SMMU_SIZE);
    if (!g_camcc_va || !g_csiphy_va || !g_csid_va || !g_vfe_va ||
        !g_gcc_va || !g_tlmm_va || !g_rsc_va || !g_cmddb_va ||
        !g_smmu_va) {
        cam_log("[camera] MMIO map failed\n");
        return -1;
    }
    return 0;
}

static uintptr_t tlmm_reg(unsigned pin) {
    return g_tlmm_va + (uintptr_t)pin * 0x1000u;
}

void cam_gpio_input(unsigned pin, unsigned pull) {
    uintptr_t base = tlmm_reg(pin);
    uint32_t ctl = cam_rd(base, 0);
    ctl &= ~((0x0fu << 2) | (7u << 6) | 3u);
    ctl |= pull & 3u;
    cam_wr(base, 0, ctl);
}

void cam_gpio_func(unsigned pin, unsigned func) {
    uintptr_t base = tlmm_reg(pin);
    uint32_t ctl = cam_rd(base, 0);
    ctl &= ~(0x0fu << 2);
    ctl |= (func & 0x0fu) << 2;
    cam_wr(base, 0, ctl);
}

void cam_gpio_output(unsigned pin, int high) {
    uintptr_t base = tlmm_reg(pin);
    uint32_t io = cam_rd(base, 4);
    if (high) {
        io |= 2u;
    } else {
        io &= ~2u;
    }
    cam_wr(base, 4, io);
    uint32_t ctl = cam_rd(base, 0);
    ctl &= ~(0x0fu << 2);
    cam_wr(base, 0, ctl | (1u << 9));
}

void cam_gpio_release(unsigned pin, int released) {
    uintptr_t base = tlmm_reg(pin);
    if (released) {
        cam_wr(base, 0, cam_rd(base, 0) & ~(1u << 9));
    } else {
        cam_wr(base, 4, cam_rd(base, 4) & ~2u);
        cam_wr(base, 0, cam_rd(base, 0) | (1u << 9));
    }
}

int cam_gpio_level(unsigned pin) {
    return (cam_rd(tlmm_reg(pin), 4) & 1u) != 0;
}
