/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / MateBook E Go (gaokun3) Himax HX83121A touchscreen driver.
 * Ported from YiYiYa duck/modules/touch/sc8280xp.c to EL0: the SPI6/GCC,
 * TLMM GPIO and Himax AHB protocol helpers live in spi6_sc8280xp.c,
 * tlmm_gpio_sc8280xp.c and this file respectively.
 */

#include "touch_himax.h"

#include "libuser.h"
#include "mk.h"
#include "spi6_sc8280xp.h"
#include "tlmm_gpio_sc8280xp.h"
#include "touch_himax_log.h"

#include <stdarg.h>
#include <stdio.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef short i16;
typedef int i32;
typedef long long i64;

/* Himax AHB-over-SPI */
#define HIMAX_FUNC_READ 0xF3
#define HIMAX_FUNC_WRITE 0xF2
#define HIMAX_AHB_ADDR 0x00
#define HIMAX_AHB_RDATA 0x08
#define HIMAX_AHB_DIR 0x0C
#define HIMAX_AHB_CONTI 0x13
#define HIMAX_AHB_INCR4 0x0D
#define HIMAX_AHB_PSW_LB 0x31
#define HIMAX_AHB_EVENT_STACK 0x30
#define HIMAX_IC_ID_REG 0x900000D0u
#define HIMAX_FW_STATUS_REG 0x900000A8u
#define HIMAX_CTRL_FW_REG 0x9000005Cu
#define HIMAX_FW_RELOAD_STATUS_REG 0x100072C0u
#define HIMAX_FW_RELOAD_DONE 0x000072C0u
#define HIMAX_DISABLE_RELOAD_REG 0x10007F00u
#define HIMAX_DISABLE_RELOAD_VAL 0x00005AA5u
#define HIMAX_SORTING_MODE_REG 0x10007F04u
#define HIMAX_NFRAME_REG 0x10007294u
#define HIMAX_RAW_OUT_SEL_REG 0x100072ECu
#define HIMAX_RAW_OUT_SEL_VAL 0x000000F6u
#define HIMAX_FW_STATE_SAFE_MODE 0x0C
#define HIMAX_EXPECTED_IC_ID 0x83121a00u

/* Touch panel GPIOs */
#define TOUCH_MODE_PIN 174
#define TOUCH_RESET_PIN 99
#define TOUCH_INT_PIN 175

/* Panel geometry: touch digitizer reports 2560x1600 landscape, the
 * OS-Anything GOP framebuffer is 1600x2560 portrait.  Rotation mode selects
 * how the landscape top-left touch coordinate maps to the portrait surface:
 *   0: x = 1599 - ty, y = tx        (rotate 90 CW)
 *   1: x = ty,        y = 2559 - tx (rotate 90 CCW)
 *   2: x = ty,        y = tx
 *   3: x = 1599 - ty, y = 2559 - tx
 */
#ifndef TOUCH_ROTATE_MODE
#define TOUCH_ROTATE_MODE 0
#endif
#define TOUCH_DISPLAY_W 1600
#define TOUCH_DISPLAY_H 2560
#define TOUCH_MAX_X 2559
#define TOUCH_MAX_Y 1599

#define TOUCH_STACK_BYTES 5132
#define TOUCH_GRID_OFFSET 4
#define TOUCH_ROWS 40
#define TOUCH_COLS 60
#define TOUCH_GRID_BYTES (TOUCH_ROWS * TOUCH_COLS * 2)
#define TOUCH_REPORT_BYTES (TOUCH_GRID_OFFSET + TOUCH_GRID_BYTES + 256)
#define TOUCH_LEGACY_REPORT_BYTES 5132
#define TOUCH_STREAM_MARKER 0xa55a
#define TOUCH_SANE_LOW 0x7e00
#define TOUCH_SANE_HIGH 0x8200
#define TOUCH_BASELINE 0x7ffe
#define TOUCH_THRESHOLD 800
#define TOUCH_CMF_EXCLUSION 250
#define TOUCH_CMF_MAX_OFFSET 500
#define TOUCH_CENTROID_RADIUS 5

static int g_touch_ready;
static oa_input_emit_fn g_emit;
static void *g_emit_ctx;
static touch_yield_fn g_touch_yield;
static unsigned long g_touch_polls;
static unsigned long g_touch_frames;
static unsigned long g_touch_events;
static unsigned long g_touch_edges;
static unsigned long g_touch_reads;
static unsigned long g_touch_fails;
static unsigned long g_touch_fallbacks;
static unsigned int g_touch_int_level;
static unsigned long g_touch_next_ms;
static unsigned long g_touch_fallback_ms;
static u8 touch_stack[TOUCH_STACK_BYTES] __attribute__((aligned(16)));
static int g_touch_report_bytes;
static i16 touch_grid[TOUCH_ROWS][TOUCH_COLS];

static struct {
    u32 x;
    u32 y;
    int down;
} touch_last;
static u32 touch_latest_x;
static u32 touch_latest_y;
static u32 touch_latest_pressure;
static int touch_move_pending;
static unsigned long touch_last_move_ms;

#define TOUCH_MOVE_FLUSH_MS 10u
#define TOUCH_QUIET_MS 8u
#define TOUCH_IDLE_QUIET_MS 24u
#define TOUCH_READ_TRIES 6

void touch_himax_log(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if ((unsigned long)n >= sizeof(buf)) {
        n = (int)sizeof(buf) - 1;
    }
    (void)oa_write(1, buf, (unsigned long)n);
}

/* ---- helpers ------------------------------------------------------------- */

static void touch_delay_us(u32 us) {
    if (us >= 1000u) {
        unsigned long ms = (us + 999u) / 1000u;
        if (ms == 0) {
            ms = 1;
        }
        (void)mk_sleep_ticks(ms);
        return;
    }
    volatile u32 n = us * 100u;
    while (n--) {
        __asm__ volatile("nop");
    }
}

static u32 get_le32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static int touch_clamp(int v, int lo, int hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* ---- TLMM GPIO / panel reset --------------------------------------------- */

static void touch_gpio_setup(void) {
    /* GPIO174 low selects SPI instead of I2C-HID. */
    tlmm_gpio_sc8280xp_config(TOUCH_MODE_PIN, TLMM_GPIO_FUNC_OUTPUT);
    tlmm_gpio_sc8280xp_pull(TOUCH_MODE_PIN, TLMM_GPIO_PULL_NONE);
    tlmm_gpio_sc8280xp_output(TOUCH_MODE_PIN, 0);

    tlmm_gpio_sc8280xp_config(TOUCH_RESET_PIN, TLMM_GPIO_FUNC_OUTPUT);
    tlmm_gpio_sc8280xp_output(TOUCH_RESET_PIN, 1);

    tlmm_gpio_sc8280xp_config(TOUCH_INT_PIN, TLMM_GPIO_FUNC_INPUT);
    /* Himax IRQ is active-low/open-drain; Gaokun3 relies on pull-up so an
     * idle line reads high.  The line pulses low for only ~25 us every ~8 ms,
     * so latch falling edges in TLMM rather than sampling the level. */
    tlmm_gpio_sc8280xp_pull(TOUCH_INT_PIN, TLMM_GPIO_PULL_UP);
    tlmm_gpio_sc8280xp_irq_falling(TOUCH_INT_PIN);
}

static void touch_pin_reset(void) {
    tlmm_gpio_sc8280xp_output(TOUCH_RESET_PIN, 0);
    touch_delay_us(50000);
    tlmm_gpio_sc8280xp_output(TOUCH_RESET_PIN, 1);
    touch_delay_us(200000);
}

/* ---- Himax AHB over SPI -------------------------------------------------- */

static int himax_write_reg8(u8 reg, u8 value) {
    u8 tx[3] = {HIMAX_FUNC_WRITE, reg, value};
    u8 rx[3];
    return spi6_sc8280xp_xfer(tx, rx, sizeof(tx));
}

static int himax_read_reg8(u8 reg, u8 *value) {
    u8 tx[4] = {HIMAX_FUNC_READ, reg, 0, 0};
    u8 rx[4];
    if (spi6_sc8280xp_xfer(tx, rx, sizeof(tx)) != 0) {
        return -1;
    }
    *value = rx[3];
    return 0;
}

static int himax_burst_mode(u8 incr4) {
    if (himax_write_reg8(HIMAX_AHB_CONTI, 0x31) != 0) {
        return -1;
    }
    return himax_write_reg8(HIMAX_AHB_INCR4, incr4);
}

static int himax_bus_wake(void) {
    u8 tx[4] = {HIMAX_FUNC_READ, HIMAX_AHB_RDATA, 0, 0};
    u8 rx[4];
    u8 conti = 0, incr4 = 0;
    if (spi6_sc8280xp_xfer(tx, rx, sizeof(tx)) != 0) {
        return -1;
    }
    for (int i = 0; i < 10; i++) {
        if (himax_burst_mode(0x10) != 0 ||
            himax_read_reg8(HIMAX_AHB_CONTI, &conti) != 0 ||
            himax_read_reg8(HIMAX_AHB_INCR4, &incr4) != 0) {
            return -1;
        }
        if (conti == 0x31 && incr4 == 0x10) {
            return 0;
        }
        touch_delay_us(1000);
    }
    return -1;
}

static int ahb_read4(u32 addr, u32 *value) {
    u8 tx[6] = {HIMAX_FUNC_WRITE, HIMAX_AHB_ADDR, 0, 0, 0, 0};
    u8 rx[6];
    u8 rd_tx[7] = {HIMAX_FUNC_READ, HIMAX_AHB_RDATA, 0, 0, 0, 0, 0};
    u8 rd[7];
    if (himax_burst_mode(0x10) != 0) {
        return -1;
    }
    for (int i = 0; i < 4; i++) {
        tx[2 + i] = (u8)(addr >> (8 * i));
    }
    if (spi6_sc8280xp_xfer(tx, rx, sizeof(tx)) != 0 ||
        himax_write_reg8(HIMAX_AHB_DIR, 0) != 0 ||
        spi6_sc8280xp_xfer(rd_tx, rd, sizeof(rd)) != 0) {
        return -1;
    }
    *value = get_le32(rd + 3);
    return himax_burst_mode(0x11);
}

static int ahb_write4(u32 addr, u32 value) {
    u8 tx[10] = {HIMAX_FUNC_WRITE, HIMAX_AHB_ADDR, 0, 0, 0, 0, 0, 0, 0, 0};
    u8 rx[10];
    if (himax_burst_mode(0x10) != 0) {
        return -1;
    }
    for (int i = 0; i < 4; i++) {
        tx[2 + i] = (u8)(addr >> (8 * i));
        tx[6 + i] = (u8)(value >> (8 * i));
    }
    if (spi6_sc8280xp_xfer(tx, rx, sizeof(tx)) != 0) {
        return -1;
    }
    return himax_burst_mode(0x11);
}

/* ---- raw-mode initialization --------------------------------------------- */

static int himax_enter_safe_mode(void) {
    u8 tx[4] = {HIMAX_FUNC_WRITE, HIMAX_AHB_PSW_LB, 0x27, 0x95};
    u8 rx[4];
    u32 fw;

    (void)ahb_write4(HIMAX_CTRL_FW_REG, 0xA5);
    touch_delay_us(10000);
    for (int i = 0; i < 5; i++) {
        if (spi6_sc8280xp_xfer(tx, rx, sizeof(tx)) != 0) {
            return -1;
        }
        touch_delay_us(10000);
        if (ahb_read4(HIMAX_FW_STATUS_REG, &fw) == 0 &&
            (fw & 0xff) == HIMAX_FW_STATE_SAFE_MODE) {
            return 0;
        }
        touch_pin_reset();
        if (himax_bus_wake() != 0) {
            return -1;
        }
    }
    return -1;
}

static int himax_assign_sorting_mode(void) {
    u32 value;
    for (int i = 0; i < 3; i++) {
        if (ahb_write4(HIMAX_SORTING_MODE_REG, 0) != 0) {
            return -1;
        }
        touch_delay_us(1000);
        if (ahb_read4(HIMAX_SORTING_MODE_REG, &value) == 0 && value == 0) {
            return 0;
        }
    }
    return -1;
}

static int touch_power_on_init(void) {
    u32 reload;
    if (himax_assign_sorting_mode() != 0 ||
        ahb_write4(HIMAX_NFRAME_REG, 1) != 0 ||
        ahb_write4(HIMAX_FW_RELOAD_STATUS_REG, 0) != 0 ||
        himax_bus_wake() != 0 || ahb_write4(HIMAX_CTRL_FW_REG, 0) != 0) {
        return -1;
    }
    touch_delay_us(10000);
    touch_pin_reset();
    reload = 0;
    for (int i = 0; i < 50; i++) {
        if (ahb_read4(HIMAX_FW_RELOAD_STATUS_REG, &reload) == 0 &&
            reload == HIMAX_FW_RELOAD_DONE) {
            break;
        }
        touch_delay_us(10000);
    }
    if (reload != HIMAX_FW_RELOAD_DONE ||
        ahb_write4(HIMAX_RAW_OUT_SEL_REG, HIMAX_RAW_OUT_SEL_VAL) != 0) {
        return -1;
    }
    touch_delay_us(10000);
    return 0;
}

/* ---- raw frame transport ------------------------------------------------- */

static int himax_event_read(u8 *buf, int len) {
    const u8 cmd[3] = {HIMAX_FUNC_READ, HIMAX_AHB_EVENT_STACK, 0};
    if (himax_burst_mode(0x11) != 0) {
        return -1;
    }
    return spi6_sc8280xp_xfer_stream(cmd, sizeof(cmd), buf, (u32)len);
}

/* Raw frames are only 125 Hz and overlap panel updates: verify the 0xa55a
 * marker and the full-report 16-bit zero checksum before trusting a grid.
 * Without this a torn read produces random peaks and wild cursor jumps. */
static int touch_report_checksum_ok(const u8 *buf, int bytes) {
    if (!buf || bytes < TOUCH_GRID_OFFSET + TOUCH_GRID_BYTES ||
        (bytes & 1)) {
        return 0;
    }
    if ((u16)(buf[0] | ((u16)buf[1] << 8)) != TOUCH_STREAM_MARKER) {
        return 0;
    }
    u32 sum = 0;
    int nonzero = 0;
    for (int i = 2; i < bytes; i += 2) {
        u16 w = (u16)(buf[i] | ((u16)buf[i + 1] << 8));
        sum += w;
        if (w) {
            nonzero = 1;
        }
    }
    return nonzero && ((sum & 0xffffu) == 0);
}

static int touch_report_grid_sane(const u8 *buf) {
    const u8 *raw = buf + TOUCH_GRID_OFFSET;
    int sane = 0;
    for (int i = 0; i < TOUCH_ROWS * TOUCH_COLS; i++) {
        u16 v = (u16)(raw[i * 2] | ((u16)raw[i * 2 + 1] << 8));
        if (v >= TOUCH_SANE_LOW && v <= TOUCH_SANE_HIGH) {
            sane++;
        }
    }
    return sane * 100 >= TOUCH_ROWS * TOUCH_COLS * 90;
}

static int himax_read_valid_frame(void) {
    int first = g_touch_report_bytes ? g_touch_report_bytes
                                     : TOUCH_REPORT_BYTES;
    if (himax_event_read(touch_stack, first) == 0 &&
        touch_report_checksum_ok(touch_stack, first) &&
        touch_report_grid_sane(touch_stack)) {
        g_touch_report_bytes = first;
        return 0;
    }
    if (g_touch_report_bytes == 0) {
        int second = TOUCH_LEGACY_REPORT_BYTES;
        if (himax_event_read(touch_stack, second) == 0 &&
            touch_report_checksum_ok(touch_stack, second) &&
            touch_report_grid_sane(touch_stack)) {
            g_touch_report_bytes = second;
            return 0;
        }
    }
    return -1;
}

static int himax_raw_ready(void) {
    const u8 *raw = touch_stack + TOUCH_GRID_OFFSET;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (himax_event_read(touch_stack, sizeof(touch_stack)) == 0) {
            for (int i = 0; i < TOUCH_GRID_BYTES; i += 2) {
                if (raw[i] != 0 || raw[i + 1] != 0) {
                    return 1;
                }
            }
        }
        touch_delay_us(20000);
    }
    return 0;
}

/* ---- frame processing ---------------------------------------------------- */

static void touch_cmf(void) {
    int r, c;
    for (r = 0; r < TOUCH_ROWS; r++) {
        int sum = 0, count = 0, offset;
        for (c = 0; c < TOUCH_COLS; c++) {
            int v = touch_grid[r][c];
            if (v > -TOUCH_CMF_EXCLUSION && v < TOUCH_CMF_EXCLUSION) {
                sum += v;
                count++;
            }
        }
        if (count == 0) {
            continue;
        }
        offset = touch_clamp(sum / count, -TOUCH_CMF_MAX_OFFSET,
                             TOUCH_CMF_MAX_OFFSET);
        for (c = 0; c < TOUCH_COLS; c++) {
            touch_grid[r][c] =
                (i16)touch_clamp(touch_grid[r][c] - offset, -32768, 32767);
        }
    }
    for (c = 0; c < TOUCH_COLS; c++) {
        int sum = 0, count = 0, offset;
        for (r = 0; r < TOUCH_ROWS; r++) {
            int v = touch_grid[r][c];
            if (v > -TOUCH_CMF_EXCLUSION && v < TOUCH_CMF_EXCLUSION) {
                sum += v;
                count++;
            }
        }
        if (count == 0) {
            continue;
        }
        offset = touch_clamp(sum / count, -TOUCH_CMF_MAX_OFFSET,
                             TOUCH_CMF_MAX_OFFSET);
        for (r = 0; r < TOUCH_ROWS; r++) {
            touch_grid[r][c] =
                (i16)touch_clamp(touch_grid[r][c] - offset, -32768, 32767);
        }
    }
}

static void touch_reject_isolated(void) {
    for (int r = 0; r < TOUCH_ROWS; r++) {
        for (int c = 0; c < TOUCH_COLS; c++) {
            int v = touch_grid[r][c];
            int nbr_sum = 0;
            int strong_nbrs = 0;
            if (v < TOUCH_THRESHOLD) {
                continue;
            }
            for (int dr = -1; dr <= 1; dr++) {
                for (int dc = -1; dc <= 1; dc++) {
                    int nr = r + dr;
                    int nc = c + dc;
                    if ((dr == 0 && dc == 0) || nr < 0 ||
                        nr >= TOUCH_ROWS || nc < 0 || nc >= TOUCH_COLS) {
                        continue;
                    }
                    int nv = touch_grid[nr][nc];
                    if (nv > 0) {
                        nbr_sum += nv;
                    }
                    if (nv >= TOUCH_THRESHOLD / 2) {
                        strong_nbrs++;
                    }
                }
            }
            if ((v >> 5) > nbr_sum || strong_nbrs < 2) {
                touch_grid[r][c] = 0;
            }
        }
    }
}

static void touch_preprocess_frame(void) {
    const u8 *raw = touch_stack + TOUCH_GRID_OFFSET;
    for (int r = 0; r < TOUCH_ROWS; r++) {
        for (int c = 0; c < TOUCH_COLS; c++) {
            int idx = r * TOUCH_COLS + c;
            u16 value = (u16)raw[idx * 2] | ((u16)raw[idx * 2 + 1] << 8);
            touch_grid[r][c] =
                (i16)touch_clamp((int)value - TOUCH_BASELINE, -32768, 32767);
        }
    }
    touch_grid[0][0] = 0;
    touch_cmf();
    touch_reject_isolated();
}

static int touch_find_peak(int *peak_r, int *peak_c) {
    int maxv = 0;
    for (int r = 0; r < TOUCH_ROWS; r++) {
        for (int c = 0; c < TOUCH_COLS; c++) {
            int v = touch_grid[r][c];
            if (v > maxv) {
                maxv = v;
                *peak_r = r;
                *peak_c = c;
            }
        }
    }
    return maxv;
}

static void touch_centroid(int mr, int mc, int maxv, u32 *x, u32 *y) {
    int r0 = mr > TOUCH_CENTROID_RADIUS ? mr - TOUCH_CENTROID_RADIUS : 0;
    int r1 = mr + TOUCH_CENTROID_RADIUS;
    int c0 = mc > TOUCH_CENTROID_RADIUS ? mc - TOUCH_CENTROID_RADIUS : 0;
    int c1 = mc + TOUCH_CENTROID_RADIUS;
    i64 w_col = 0, w_row = 0;
    i32 w_total = 0;
    if (r1 >= TOUCH_ROWS) r1 = TOUCH_ROWS - 1;
    if (c1 >= TOUCH_COLS) c1 = TOUCH_COLS - 1;
    for (int r = r0; r <= r1; r++) {
        for (int c = c0; c <= c1; c++) {
            int v = touch_grid[r][c];
            if (v <= 0 || v < maxv / 2) {
                continue;
            }
            w_col += (i64)(c * 256 + 128) * v;
            w_row += (i64)(r * 256 + 128) * v;
            w_total += v;
        }
    }
    if (w_total <= 0) {
        w_col = (i64)(mc * 256 + 128);
        w_row = (i64)(mr * 256 + 128);
        w_total = 1;
    }
    *x = (u32)(w_col / w_total) / 6u;
    *y = (u32)((w_row / w_total) * 5 / 32);
    if (*x > TOUCH_MAX_X) *x = TOUCH_MAX_X;
    if (*y > TOUCH_MAX_Y) *y = TOUCH_MAX_Y;
    /* MateBook E Go panel raw origin is bottom-right. */
    *x = TOUCH_MAX_X - *x;
    *y = TOUCH_MAX_Y - *y;
}

static void touch_map_to_display(u32 tx, u32 ty, int *out_x, int *out_y) {
    u32 x = tx;
    u32 y = ty;
#if TOUCH_ROTATE_MODE == 0
    *out_x = (int)(TOUCH_DISPLAY_W - 1u - y);
    *out_y = (int)x;
#elif TOUCH_ROTATE_MODE == 1
    *out_x = (int)y;
    *out_y = (int)(TOUCH_DISPLAY_H - 1u - x);
#elif TOUCH_ROTATE_MODE == 2
    *out_x = (int)y;
    *out_y = (int)x;
#else
    *out_x = (int)(TOUCH_DISPLAY_W - 1u - y);
    *out_y = (int)(TOUCH_DISPLAY_H - 1u - x);
#endif
}

static void touch_push_event(u32 x, u32 y, u32 pressure, u32 down) {
    int lx = 0, ly = 0;
    if (!g_emit) {
        return;
    }
    g_touch_events++;
    touch_map_to_display(x, y, &lx, &ly);
    oa_input_event_t ev;
    ev.type = OA_INPUT_EVENT_TOUCH;
    ev.code = pressure;
    ev.value = down ? 1 : 0;
    ev.x = lx;
    ev.y = ly;
    ev.wheel = 0;
    g_emit(&ev, g_emit_ctx);
}

/* ---- public entry points ------------------------------------------------- */

int touch_ready(void) {
    return g_touch_ready;
}

void touch_get_stats(unsigned long *polls, unsigned long *frames,
                     unsigned long *events, unsigned int *int_level) {
    if (polls) {
        *polls = g_touch_polls;
    }
    if (frames) {
        *frames = g_touch_frames;
    }
    if (events) {
        *events = g_touch_events;
    }
    if (int_level) {
        *int_level = g_touch_int_level;
    }
}

void touch_get_debug_stats(unsigned long *edges, unsigned long *reads,
                           unsigned long *fails, unsigned long *fallbacks) {
    if (edges) *edges = g_touch_edges;
    if (reads) *reads = g_touch_reads;
    if (fails) *fails = g_touch_fails;
    if (fallbacks) *fallbacks = g_touch_fallbacks;
}

void touch_himax_set_event_sink(oa_input_emit_fn sink, void *ctx) {
    g_emit = sink;
    g_emit_ctx = ctx;
}

void touch_himax_set_yield(touch_yield_fn fn) {
    g_touch_yield = fn;
}

void touch_himax_yield(void) {
    if (g_touch_yield) {
        g_touch_yield();
    }
}

int touch_init(void) {
    u32 icid = 0;
    if (g_touch_ready) {
        return 0;
    }
    if (tlmm_gpio_sc8280xp_init() != 0) {
        touch_himax_log("[touch] tlmm unavailable\n");
        return -1;
    }
    if (spi6_sc8280xp_init() != 0) {
        touch_himax_log("[touch] spi6 unavailable\n");
        return -1;
    }
    touch_gpio_setup();
    touch_pin_reset();
    if (himax_bus_wake() != 0) {
        touch_himax_log("[touch] bus wake failed\n");
        return -1;
    }

    /* Fast path: this panel accepts RAW_OUT_SEL without a second reset. */
    if (ahb_write4(HIMAX_RAW_OUT_SEL_REG, HIMAX_RAW_OUT_SEL_VAL) == 0) {
        touch_delay_us(20000);
        if (himax_raw_ready()) {
            touch_himax_log("[touch] raw mode ready\n");
            g_touch_ready = 1;
            return 0;
        }
    }
    touch_himax_log("[touch] direct raw mode not ready, trying safe mode\n");
    if (himax_enter_safe_mode() != 0) {
        touch_himax_log("[touch] safe mode failed\n");
        return -1;
    }
    if (ahb_read4(HIMAX_IC_ID_REG, &icid) != 0 || icid != HIMAX_EXPECTED_IC_ID) {
        touch_himax_log("[touch] IC_ID check failed %08x\n", icid);
        return -1;
    }
    if (ahb_write4(HIMAX_DISABLE_RELOAD_REG, HIMAX_DISABLE_RELOAD_VAL) != 0) {
        touch_himax_log("[touch] disable reload failed\n");
        return -1;
    }
    if (touch_power_on_init() != 0) {
        touch_himax_log("[touch] power-on init failed\n");
        return -1;
    }
    if (!himax_raw_ready()) {
        touch_himax_log("[touch] raw frame not ready\n");
        return -1;
    }
    touch_himax_log("[touch] raw mode ready\n");
    g_touch_ready = 1;
    return 0;
}

static int touch_flush_move(unsigned long now, int force) {
    if (!touch_last.down || !touch_move_pending) {
        return 0;
    }
    if (!force &&
        (touch_last_move_ms == 0 ||
         now < touch_last_move_ms + TOUCH_MOVE_FLUSH_MS)) {
        return 0;
    }
    touch_push_event(touch_latest_x, touch_latest_y, touch_latest_pressure, 1);
    touch_last.x = touch_latest_x;
    touch_last.y = touch_latest_y;
    touch_last_move_ms = now;
    touch_move_pending = 0;
    return 1;
}

int touch_poll(void) {
    static int error_logged;
    static int warmup_frames = 3;
    static int event_logged;
    u32 x = 0, y = 0;
    int mr = 0, mc = 0;
    int ret = 0;

    if (!g_touch_ready) {
        return 0;
    }
    g_touch_polls++;
    unsigned long now = (unsigned long)oa_clock_ms();
    ret = touch_flush_move(now, 0);

    if (g_touch_next_ms != 0 && now < g_touch_next_ms) {
        return ret;
    }
    g_touch_int_level = tlmm_gpio_sc8280xp_input(TOUCH_INT_PIN);
    g_touch_fallbacks++;
    int read_ok = 0;
    for (int attempt = 0; attempt < TOUCH_READ_TRIES; attempt++) {
        g_touch_reads++;
        if (himax_read_valid_frame() == 0) {
            read_ok = 1;
            break;
        }
        g_touch_fails++;
        if (attempt + 1 < TOUCH_READ_TRIES) {
            touch_himax_yield();
        }
    }
    if (!read_ok) {
        if (!error_logged) {
            touch_himax_log("[touch] frame read failed\n");
            error_logged = 1;
        }
        unsigned long done = (unsigned long)oa_clock_ms();
        g_touch_next_ms =
            done + (touch_last.down ? TOUCH_QUIET_MS : TOUCH_IDLE_QUIET_MS);
        g_touch_fallback_ms = g_touch_next_ms;
        return ret;
    }
    now = (unsigned long)oa_clock_ms();
    g_touch_frames++;
    if (warmup_frames > 0) {
        warmup_frames--;
        goto schedule;
    }
    touch_preprocess_frame();
    int maxv = touch_find_peak(&mr, &mc);
    if (maxv < TOUCH_THRESHOLD) {
        if (touch_last.down) {
            touch_push_event(touch_latest_x, touch_latest_y, 0, 0);
            touch_last.x = touch_latest_x;
            touch_last.y = touch_latest_y;
            touch_last.down = 0;
            touch_move_pending = 0;
            touch_last_move_ms = now;
            ret = 1;
        }
        goto schedule;
    }
    touch_centroid(mr, mc, maxv, &x, &y);
    touch_latest_x = x;
    touch_latest_y = y;
    touch_latest_pressure = (u32)maxv;
    if (!touch_last.down) {
        /* Press edges bypass movement coalescing. */
        touch_push_event(x, y, (u32)maxv, 1);
        if (event_logged < 8) {
            int lx = 0, ly = 0;
            touch_map_to_display(x, y, &lx, &ly);
            touch_himax_log(
                "[touch] down raw=%u,%u display=%d,%d pressure=%d\n", x, y,
                lx, ly, maxv);
            event_logged++;
        }
        touch_last.x = x;
        touch_last.y = y;
        touch_last.down = 1;
        touch_move_pending = 0;
        touch_last_move_ms = now;
        ret = 1;
    } else {
        int dx = (int)x - (int)touch_last.x;
        int dy = (int)y - (int)touch_last.y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx > 2 || dy > 2) {
            touch_move_pending = 1;
            if (touch_flush_move(now, 0)) {
                ret = 1;
            }
        }
    }
schedule:
    {
        /* Quiet gap after a complete read, not from its start: a read takes
         * ~5 ms, so starting the next one mid-transfer tears the report. */
        unsigned long quiet =
            touch_last.down ? TOUCH_QUIET_MS : TOUCH_IDLE_QUIET_MS;
        unsigned long done = (unsigned long)oa_clock_ms();
        g_touch_next_ms = done + quiet;
        g_touch_fallback_ms = g_touch_next_ms;
    }
    return ret;
}
