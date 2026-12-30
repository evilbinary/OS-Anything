/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Raspberry Pi 5 / BCM2712 fan driver (EL0 user implementation).
 *
 * Reference: YiYiYa duck/modules/fan/raspi5.c and duck/modules/cpu/raspi5.c.
 *
 * Pi5 official fan wiring:
 *   PWM  = RP1 PWM1 channel 3, ~24kHz, inverted polarity
 *   pin  = RP1 GPIO45 (funcsel 0 = PWM1, pull-down)
 *   TACH = RP1 M-core firmware publishes RPM in channel 2 PHASE register
 *
 * The RP1 register window is mapped at 0x48600000 by the app MMIO resource.
 * CPU temperature comes from the BCM2712 VideoCore firmware mailbox property
 * channel GET_TEMPERATURE (0x00030006) on the mailbox device page, mapped
 * through rt_map_device() at runtime because an app has a single app-MMIO
 * resource window.
 */

#include "fan_ops.h"
#include "gpio.h"
#include "runtime.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

#if defined(OA_USER_MODE)
#define FAN_RP1_BASE 0x48600000UL
#else
#define FAN_RP1_BASE 0x1F00000000UL
#endif

#define FAN_RP1_PWM1_OFF 0x9C000U
#define FAN_RP1_CLOCKS_OFF 0x18000U
#define FAN_PWM_GPIO 45U

/* RP1 PWM1 registers (offsets from pwm-rp1.c). */
#define PWM_GLB_CTRL 0x000U
#define PWM_GLB_CTRL_EN(ch) (1U << (ch))
#define PWM_GLB_CTRL_UPDATE (1U << 31)
#define PWM_CHAN_CTRL(ch) (0x014U + (ch) * 0x10U)
#define PWM_CTRL_MODE_TE_MS 0x1U
#define PWM_CTRL_POLARITY (1U << 3)
#define PWM_CTRL_FIFO_POP (1U << 8)
#define PWM_RANGE(ch) (0x018U + (ch) * 0x10U)
#define PWM_PHASE(ch) (0x01CU + (ch) * 0x10U)
#define PWM_DUTY(ch) (0x020U + (ch) * 0x10U)

/* RP1 clock manager PWM1. */
#define CLK_PWM1_CTRL 0x084U
#define CLK_PWM1_DIV_INT 0x088U
#define CLK_PWM1_DIV_FRAC 0x08CU
#define CLK_CTRL_ENABLE (1U << 11)
#define CLK_CTRL_AUXSRC(x) ((x) << 5)
#define CLK_CTRL_SRC_AUX 0x1U
#define CLK_SRC_MASK 0x1FU
#define CLK_PWM1_SRC_XOSC 2U

#define FAN_PWM_CHAN 3U
#define FAN_PWM_CLK_HZ 50000000ULL
#define FAN_PWM_PERIOD_NS 41566ULL
#define FAN_PWM_RANGE_TICKS \
    ((u32)((FAN_PWM_CLK_HZ * FAN_PWM_PERIOD_NS) / 1000000000ULL))

/* BCM2712 firmware mailbox property channel. */
#define FAN_MBX_PHYS 0x107C013000UL
#define FAN_MBX_PAGE_SIZE 0x1000UL
#define FAN_MBX_REG_OFF 0x880U
#define MBOX_READ 0x00U
#define MBOX_STATUS 0x18U
#define MBOX_WRITE 0x20U
#define MBOX_STATUS_WF (1U << 31)
#define MBOX_STATUS_RE (1U << 30)
#define MBOX_PROP_CHANNEL 8U
#define VC_SUCCESS 0x80000000U
#define VC_TAG_GET_TEMPERATURE 0x00030006U

typedef struct __attribute__((aligned(16))) {
    u32 size;
    u32 req_code;
    u32 tag;
    u32 buf_size;
    u32 data_size;
    u32 dev_id;
    u32 value;
    u32 end;
} fan_mbox_temp_t;

static int g_fan_ready;
static unsigned int g_fan_level = FAN_LEVEL_DEFAULT;
static volatile u32 *g_mbox_regs;
static int g_mbox_state; /* 0 = unmapped, 1 = mapped, -1 = failed */

static inline void fan_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline u32 rp1_rd(u32 off) {
    return *(volatile u32 *)(unsigned long)(FAN_RP1_BASE + off);
}

static inline void rp1_wr(u32 off, u32 value) {
    *(volatile u32 *)(unsigned long)(FAN_RP1_BASE + off) = value;
    fan_barrier();
}

static u32 fan_level_to_duty(unsigned int level) {
    u32 pct = (u32)(level * 10U);
    return (u32)(((u64)FAN_PWM_RANGE_TICKS * (u64)pct) / 100ULL);
}

/* Level 0 gates the channel off (independent of polarity). */
static void fan_commit(unsigned int level) {
    u32 glb = rp1_rd(FAN_RP1_PWM1_OFF + PWM_GLB_CTRL);
    if (level == 0) {
        glb &= ~PWM_GLB_CTRL_EN(FAN_PWM_CHAN);
    } else {
        glb |= PWM_GLB_CTRL_EN(FAN_PWM_CHAN);
    }
    rp1_wr(FAN_RP1_PWM1_OFF + PWM_GLB_CTRL, glb | PWM_GLB_CTRL_UPDATE);
}

static void fan_hw_set_level(unsigned int level) {
    if (level > FAN_LEVEL_MAX) {
        level = FAN_LEVEL_MAX;
    }
    if (!g_fan_ready) {
        return;
    }
    rp1_wr(FAN_RP1_PWM1_OFF + PWM_DUTY(FAN_PWM_CHAN),
           fan_level_to_duty(level));
    fan_commit(level);
}

/* Preserve a bootloader-enabled clock; otherwise enable xosc 50MHz unity. */
static void fan_clk_init(void) {
    u32 ctrl = rp1_rd(FAN_RP1_CLOCKS_OFF + CLK_PWM1_CTRL);
    if ((ctrl & CLK_CTRL_ENABLE) != 0) {
        return;
    }
    rp1_wr(FAN_RP1_CLOCKS_OFF + CLK_PWM1_DIV_INT, 1);
    rp1_wr(FAN_RP1_CLOCKS_OFF + CLK_PWM1_DIV_FRAC, 0);
    ctrl &= ~(CLK_CTRL_AUXSRC(0x1FU) | CLK_SRC_MASK);
    ctrl |= CLK_CTRL_SRC_AUX | CLK_CTRL_AUXSRC(CLK_PWM1_SRC_XOSC);
    rp1_wr(FAN_RP1_CLOCKS_OFF + CLK_PWM1_CTRL, ctrl);
    rp1_wr(FAN_RP1_CLOCKS_OFF + CLK_PWM1_CTRL, ctrl | CLK_CTRL_ENABLE);
}

static void fan_gpio_init(void) {
    gpio_config(0, FAN_PWM_GPIO, GPIO_FUNC_ALTF0);
    gpio_pull(0, FAN_PWM_GPIO, GPIO_PULL_DOWN);
}

static void fan_pwm_init(void) {
    fan_clk_init();
    fan_gpio_init();
    rp1_wr(FAN_RP1_PWM1_OFF + PWM_RANGE(FAN_PWM_CHAN),
           FAN_PWM_RANGE_TICKS);
    rp1_wr(FAN_RP1_PWM1_OFF + PWM_DUTY(FAN_PWM_CHAN),
           fan_level_to_duty(FAN_LEVEL_DEFAULT));
    rp1_wr(FAN_RP1_PWM1_OFF + PWM_CHAN_CTRL(FAN_PWM_CHAN),
           PWM_CTRL_FIFO_POP | PWM_CTRL_POLARITY | PWM_CTRL_MODE_TE_MS);
    g_fan_ready = 1;
    g_fan_level = FAN_LEVEL_DEFAULT;
    fan_commit(FAN_LEVEL_DEFAULT);
    (void)rp1_rd(FAN_RP1_PWM1_OFF + PWM_PHASE(2));
}

static int fan_mbox_ensure(void) {
    if (g_mbox_state > 0) {
        return 0;
    }
    if (g_mbox_state < 0) {
        return -1;
    }
    g_mbox_state = -1;
    long va = rt_map_device(FAN_MBX_PHYS, FAN_MBX_PAGE_SIZE);
    if (va <= 0) {
        return -1;
    }
    g_mbox_regs = (volatile u32 *)((unsigned long)va + FAN_MBX_REG_OFF);
    g_mbox_state = 1;
    return 0;
}

static int fan_mbox_post(u32 addr) {
    if (!g_mbox_regs) {
        return -1;
    }
    u32 t;
    for (t = 0; t < 1000000U; t++) {
        if ((g_mbox_regs[MBOX_STATUS / 4] & MBOX_STATUS_RE) != 0) {
            break;
        }
        (void)g_mbox_regs[MBOX_READ / 4];
    }
    if (t >= 1000000U) {
        return -1;
    }
    for (t = 0; t < 1000000U; t++) {
        if ((g_mbox_regs[MBOX_STATUS / 4] & MBOX_STATUS_WF) == 0) {
            break;
        }
    }
    if (t >= 1000000U) {
        return -1;
    }
    g_mbox_regs[MBOX_WRITE / 4] = (addr & ~0x0fU) | MBOX_PROP_CHANNEL;
    fan_barrier();
    for (t = 0; t < 1000000U; t++) {
        u32 status = g_mbox_regs[MBOX_STATUS / 4];
        if ((status & MBOX_STATUS_RE) == 0) {
            u32 msg = g_mbox_regs[MBOX_READ / 4];
            if ((msg & 0x0fU) == MBOX_PROP_CHANNEL) {
                return 0;
            }
        }
    }
    return -1;
}

static int fan_read_temp(int *milli_celsius) {
    if (!milli_celsius) {
        return -22;
    }
    if (!g_fan_ready || fan_mbox_ensure() != 0) {
        return -5;
    }
    static fan_mbox_temp_t msg;
    msg.size = (u32)sizeof(msg);
    msg.req_code = 0;
    msg.tag = VC_TAG_GET_TEMPERATURE;
    msg.buf_size = 8;
    msg.data_size = 0;
    msg.dev_id = 0;
    msg.value = 0;
    msg.end = 0;
    long phys = rt_phys(&msg);
    if (phys <= 0 || (unsigned long)phys > 0xFFFFFFFFUL ||
        ((unsigned long)phys & 0x0fUL) != 0) {
        return -5;
    }
    if (rt_cache_flush((unsigned long)&msg, sizeof(msg)) < 0) {
        return -5;
    }
    if (fan_mbox_post((u32)phys) != 0) {
        return -5;
    }
    if (rt_cache_flush((unsigned long)&msg, sizeof(msg)) < 0) {
        return -5;
    }
    if (msg.req_code != VC_SUCCESS || (msg.data_size & 0x80000000U) == 0) {
        return -5;
    }
    *milli_celsius = (int)msg.value;
    return 0;
}

static int fan_bcm2712_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_fan_ready) {
        return 0;
    }
    fan_pwm_init();
    (void)fan_mbox_ensure();
    return 0;
}

static int fan_bcm2712_set_level_instance(int instance, unsigned int level) {
    if (instance != 0 || !g_fan_ready) {
        return -22;
    }
    if (level > FAN_LEVEL_MAX) {
        return -22;
    }
    g_fan_level = level;
    fan_hw_set_level(level);
    return 0;
}

static int fan_bcm2712_get_level_instance(int instance, unsigned int *level) {
    if (instance != 0 || !g_fan_ready || !level) {
        return -22;
    }
    *level = g_fan_level;
    return 0;
}

static int fan_bcm2712_temp_instance(int instance, int *milli_celsius) {
    if (instance != 0 || !g_fan_ready) {
        return -22;
    }
    return fan_read_temp(milli_celsius);
}

const oa_fan_ops_t fan_bcm2712_ops = {
    .init = fan_bcm2712_init_instance,
    .set_level = fan_bcm2712_set_level_instance,
    .get_level = fan_bcm2712_get_level_instance,
    .temp = fan_bcm2712_temp_instance,
};

#ifndef OA_FAN_OPS_ONLY
#define FAN_HANDLES 4
static int g_handles[FAN_HANDLES] = {-1, -1, -1, -1};

static int fan_text_same(const char *a, const char *b) {
    if (!a || !b) {
        return a == b;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int fan_parse_name(const char *name) {
    if (!name || !name[0] || fan_text_same(name, "fan0") ||
        fan_text_same(name, "fan") || fan_text_same(name, "0")) {
        return 0;
    }
    return -1;
}

static int fan_handle_instance(int dev) {
    if (dev < 0 || dev >= FAN_HANDLES || g_handles[dev] < 0) {
        return -1;
    }
    return g_handles[dev];
}

int fan_open(const char *name) {
    int instance = fan_parse_name(name);
    if (instance < 0) {
        return -2;
    }
    if (fan_bcm2712_ops.init(instance) != 0) {
        return -2;
    }
    for (int i = 0; i < FAN_HANDLES; i++) {
        if (g_handles[i] < 0) {
            g_handles[i] = instance;
            return i;
        }
    }
    return -12;
}

int fan_close(int dev) {
    if (fan_handle_instance(dev) < 0) {
        return -22;
    }
    g_handles[dev] = -1;
    return 0;
}

int fan_set_level(int dev, unsigned int level) {
    int instance = fan_handle_instance(dev);
    return instance >= 0
               ? fan_bcm2712_ops.set_level(instance, level)
               : -22;
}

int fan_get_level(int dev, unsigned int *level) {
    int instance = fan_handle_instance(dev);
    return instance >= 0
               ? fan_bcm2712_ops.get_level(instance, level)
               : -22;
}

int fan_get_temp(int dev, int *milli_celsius) {
    int instance = fan_handle_instance(dev);
    return instance >= 0
               ? fan_bcm2712_ops.temp(instance, milli_celsius)
               : -22;
}
#endif /* OA_FAN_OPS_ONLY */
