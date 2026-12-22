/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / MateBook E Go (gaokun3) Himax HX83121A touchscreen over
 * QUPv3 SPI6.  Ported from YiYiYa duck/modules/touch/sc8280xp.c,
 * spi/sc8280xp.c and gpio/sc8280xp.c to EL0 using mk_map_device().
 *
 * Hardware layout (mainline sc8280xp-huawei-gaokun3):
 *   TLMM       0x00F100000  1 MiB   (GPIO174=MODE, GPIO99=RESET, GPIO175=INT)
 *   QUPv3 SE6  0x00998000   16 KiB  (SPI6 master, FIFO polling, no DMA/IRQ)
 *   GCC        0x00100000   384 KiB (QUP0 CORE/CORE_2X/SE6 vote)
 */

#include "touch_himax.h"

#include "libuser.h"
#include "mk.h"
#include "sc_usb.h"

typedef short i16;
typedef int i32;
typedef long long i64;
typedef unsigned short u16;

#define TLMM_BASE 0x00F100000UL
#define TLMM_SIZE 0x00100000UL
#define SE6_BASE 0x00998000UL
#define SE6_SIZE 0x00004000UL
#define GCC_BASE 0x00100000UL
#define GCC_SIZE 0x00060000UL

/* GCC */
#define GCC_VOTE_OFF 0x52008u
#define GCC_SE6_CBCR_OFF 0x17864u
#define GCC_CLOCK_OFF (1u << 31)

/* GENI/SPI register offsets */
#define GENI_FORCE_DEFAULT 0x020
#define GENI_OUTPUT_CTRL 0x024
#define GENI_CGC_CTRL 0x028
#define GENI_SER_M_CLK_CFG 0x048
#define GENI_IF_DISABLE_RO 0x064
#define GENI_FW_REVISION_RO 0x068
#define GENI_CLK_SEL 0x07c
#define SE_HW_PARAM_0 0xE24
#define SE_HW_PARAM_1 0xE28
#define SE_GSI_EVENT_EN 0xE18
#define SE_IRQ_EN 0xE1C
#define SE_DMA_GENERAL_CFG 0xE30
#define GENI_DMA_MODE_EN 0x258
#define SPI_CPHA 0x224
#define SPI_LOOPBACK 0x22C
#define SPI_CPOL 0x230
#define SPI_DEMUX_OUTPUT_INV 0x24C
#define SPI_DEMUX_SEL 0x250
#define GENI_BYTE_GRAN 0x254
#define SPI_TRANS_CFG 0x25C
#define GENI_TX_PACKING_CFG0 0x260
#define GENI_TX_PACKING_CFG1 0x264
#define SPI_WORD_LEN 0x268
#define SPI_TX_TRANS_LEN 0x26C
#define SPI_RX_TRANS_LEN 0x270
#define SPI_DELAY_COUNTERS 0x278
#define GENI_RX_PACKING_CFG0 0x284
#define GENI_RX_PACKING_CFG1 0x288
#define GENI_M_CMD0 0x600
#define GENI_M_IRQ_STATUS 0x610
#define GENI_M_IRQ_EN 0x614
#define GENI_M_IRQ_CLEAR 0x618
#define GENI_S_IRQ_CLEAR 0x648
#define GENI_TX_FIFO 0x700
#define GENI_RX_FIFO 0x780
#define GENI_TX_FIFO_STATUS 0x800
#define GENI_RX_FIFO_STATUS 0x804
#define GENI_TX_WATERMARK 0x80C
#define GENI_RX_WATERMARK 0x810
#define GENI_RX_RFR_WATERMARK 0x814
#define SE_DMA_TX_IRQ_CLR 0xC44
#define SE_DMA_RX_IRQ_CLR 0xD44

#define SPI_CS_ASSERT 8u
#define SPI_CS_DEASSERT 9u
#define M_IRQ_DONE (1u << 0)
#define M_IRQ_ERRORS                                                          \
    ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 24) | (1u << 25) |            \
     (1u << 28) | (1u << 29))
#define SPI_FULL_DUPLEX ((3u << 27) | 4u)
#define SPI_STREAM_CHUNK_MAX 56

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
#define TOUCH_BASELINE 0x7ffe
#define TOUCH_THRESHOLD 800
#define TOUCH_CMF_EXCLUSION 250
#define TOUCH_CMF_MAX_OFFSET 500
#define TOUCH_CENTROID_RADIUS 5

static volatile u32 *g_tlmm;
static volatile u32 *g_se6;
static volatile u32 *g_gcc;
static int g_spi_ready;
static int g_touch_ready;
static u32 g_spi_fifo_depth;
static u32 g_spi_rx_fifo_depth;

static u8 touch_stack[TOUCH_STACK_BYTES] __attribute__((aligned(16)));
static i16 touch_grid[TOUCH_ROWS][TOUCH_COLS];

static struct {
    u32 x;
    u32 y;
    int down;
} touch_last;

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

/* ---- TLMM GPIO ----------------------------------------------------------- */

#define TLMM_CFG_PULL_MSK 0x3u
#define TLMM_CFG_FUNC_SHIFT 2
#define TLMM_CFG_FUNC_MSK (0x7u << TLMM_CFG_FUNC_SHIFT)
#define TLMM_CFG_DRIVE_SHIFT 6
#define TLMM_CFG_OE (1u << 9)
#define GPIO_FUNC_INPUT 0x15u
#define GPIO_FUNC_OUTPUT 0x35u
#define GPIO_FUNC_ALTF1 1u
#define GPIO_PULL_NONE 0u
#define GPIO_PULL_DOWN 1u

static u32 gpio_rd(u32 pin, u32 off) {
    return g_tlmm[((u64)pin * 0x1000u + off) / 4u];
}

static void gpio_wr(u32 pin, u32 off, u32 val) {
    g_tlmm[((u64)pin * 0x1000u + off) / 4u] = val;
}

static void gpio_config(u32 pin, u32 func_val) {
    u32 cfg = gpio_rd(pin, 0x00);
    u32 func;
    cfg &= ~TLMM_CFG_FUNC_MSK;
    cfg |= (3u << TLMM_CFG_DRIVE_SHIFT);
    if (func_val == GPIO_FUNC_INPUT) {
        func = 0;
        cfg &= ~TLMM_CFG_OE;
    } else if (func_val == GPIO_FUNC_OUTPUT) {
        func = 0;
        cfg |= TLMM_CFG_OE;
    } else {
        func = func_val & 0x7u;
        cfg &= ~TLMM_CFG_OE;
    }
    cfg |= (func << TLMM_CFG_FUNC_SHIFT);
    gpio_wr(pin, 0x00, cfg);
}

static void gpio_pull(u32 pin, u32 pull_val) {
    u32 cfg = gpio_rd(pin, 0x00);
    u32 pull;
    if (pull_val == 3) {
        pull = 3;
    } else if (pull_val == 1) {
        pull = 1;
    } else {
        pull = 0;
    }
    cfg &= ~TLMM_CFG_PULL_MSK;
    cfg |= pull;
    gpio_wr(pin, 0x00, cfg);
}

static void gpio_output(u32 pin, u32 val) {
    u32 v = gpio_rd(pin, 0x04);
    v &= ~(1u << 1);
    if (val) {
        v |= (1u << 1);
    }
    gpio_wr(pin, 0x04, v);
}

static u32 gpio_input(u32 pin) {
    return gpio_rd(pin, 0x04) & 1u;
}

static void touch_gpio_setup(void) {
    /* GPIO174 low selects SPI instead of I2C-HID. */
    gpio_config(TOUCH_MODE_PIN, GPIO_FUNC_OUTPUT);
    gpio_pull(TOUCH_MODE_PIN, GPIO_PULL_NONE);
    gpio_output(TOUCH_MODE_PIN, 0);

    gpio_config(TOUCH_RESET_PIN, GPIO_FUNC_OUTPUT);
    gpio_output(TOUCH_RESET_PIN, 1);

    gpio_config(TOUCH_INT_PIN, GPIO_FUNC_INPUT);
    gpio_pull(TOUCH_INT_PIN, GPIO_PULL_NONE);
}

static void touch_pin_reset(void) {
    gpio_output(TOUCH_RESET_PIN, 0);
    touch_delay_us(50000);
    gpio_output(TOUCH_RESET_PIN, 1);
    touch_delay_us(200000);
}

static int touch_wait_frame(void) {
    for (int i = 0; i < 5000; i++) {
        if (!gpio_input(TOUCH_INT_PIN)) {
            return 1;
        }
        touch_delay_us(1);
    }
    return 0;
}

/* ---- QUPv3 SE6 SPI6 ------------------------------------------------------ */

static u32 se_rd(u32 off) {
    return g_se6[off / 4u];
}

static void se_wr(u32 off, u32 v) {
    g_se6[off / 4u] = v;
}

static int spi_clocks_on(void) {
    u32 v = g_gcc[GCC_VOTE_OFF / 4u];
    g_gcc[GCC_VOTE_OFF / 4u] = v | 0x00010300u;
    for (int i = 0; i < 1000; i++) {
        if (!(g_gcc[GCC_SE6_CBCR_OFF / 4u] & GCC_CLOCK_OFF)) {
            return 0;
        }
        touch_delay_us(10);
    }
    sc_log("[touch] gcc se6 branch stayed off\n");
    return -1;
}

static void spi_pins_init(void) {
    /* MISO 154 / MOSI 155 / CLK 156 / CS 157 -> qup6 (func 1). */
    gpio_config(154, GPIO_FUNC_ALTF1);
    gpio_config(155, GPIO_FUNC_ALTF1);
    gpio_config(156, GPIO_FUNC_ALTF1);
    gpio_config(157, GPIO_FUNC_ALTF1);
    gpio_pull(154, GPIO_PULL_DOWN);
    gpio_pull(155, GPIO_PULL_NONE);
    gpio_pull(156, GPIO_PULL_NONE);
    gpio_pull(157, GPIO_PULL_NONE);
}

static int spi_engine_init(void) {
    u32 rev = se_rd(GENI_FW_REVISION_RO);
    u32 fifo;
    if (((rev >> 8) & 0xff) != 1) {
        sc_log("[touch] spi6 not a SPI engine rev=%08x\n", rev);
        return -1;
    }
    if (se_rd(GENI_IF_DISABLE_RO) & 1u) {
        sc_log("[touch] spi6 fifo interface disabled\n");
        return -1;
    }
    fifo = (se_rd(SE_HW_PARAM_0) >> 16) & 0x3f;
    g_spi_fifo_depth = fifo;
    g_spi_rx_fifo_depth = (se_rd(SE_HW_PARAM_1) >> 16) & 0x3f;
    if (fifo < 4 || g_spi_rx_fifo_depth < 4) {
        sc_log("[touch] spi6 fifo depth invalid tx=%u rx=%u\n", fifo,
               g_spi_rx_fifo_depth);
        return -1;
    }

    se_wr(SE_GSI_EVENT_EN, 0);
    se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
    se_wr(GENI_S_IRQ_CLEAR, 0xffffffffu);
    se_wr(SE_DMA_TX_IRQ_CLR, 0xffffffffu);
    se_wr(SE_DMA_RX_IRQ_CLR, 0xffffffffu);
    se_wr(GENI_CGC_CTRL, se_rd(GENI_CGC_CTRL) | 0x7fu);
    se_wr(SE_DMA_GENERAL_CFG, se_rd(SE_DMA_GENERAL_CFG) | 0xfu);
    se_wr(GENI_OUTPUT_CTRL, 0x7fu);
    se_wr(GENI_FORCE_DEFAULT, 1);
    se_wr(GENI_DMA_MODE_EN, se_rd(GENI_DMA_MODE_EN) & ~1u);
    se_wr(GENI_RX_WATERMARK, fifo - 3);
    se_wr(GENI_RX_RFR_WATERMARK, g_spi_rx_fifo_depth - 2);
    se_wr(GENI_TX_WATERMARK, 0);
    se_wr(SE_IRQ_EN, se_rd(SE_IRQ_EN) | 0xfu);
    se_wr(GENI_M_IRQ_EN, se_rd(GENI_M_IRQ_EN) | 0x7fc0007fu);
    se_wr(SPI_LOOPBACK, 0);
    se_wr(SPI_DEMUX_SEL, 0);
    se_wr(SPI_CPHA, 1);
    se_wr(SPI_CPOL, 4);
    se_wr(SPI_DEMUX_OUTPUT_INV, 0);
    se_wr(SPI_TRANS_CFG, se_rd(SPI_TRANS_CFG) & ~2u);
    se_wr(GENI_TX_PACKING_CFG0, 0x0007f8feu);
    se_wr(GENI_TX_PACKING_CFG1, 0x000ffefeu);
    se_wr(GENI_RX_PACKING_CFG0, 0x0007f8feu);
    se_wr(GENI_RX_PACKING_CFG1, 0x000ffefeu);
    se_wr(GENI_BYTE_GRAN, 0);
    se_wr(SPI_WORD_LEN, 4);
    se_wr(SPI_DELAY_COUNTERS, 3);
    se_wr(GENI_CLK_SEL, 0);
    se_wr(GENI_SER_M_CLK_CFG, (2u << 4) | 1u);
    return 0;
}

static int spi_cs_cmd(u32 opcode) {
    u32 st;
    u32 spin = 0;
    se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
    se_wr(GENI_M_CMD0, opcode << 27);
    for (;;) {
        st = se_rd(GENI_M_IRQ_STATUS);
        if (st & M_IRQ_DONE) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            return 0;
        }
        if (st & M_IRQ_ERRORS) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            return -1;
        }
        if (++spin > 20000) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            return -2;
        }
        touch_delay_us(50);
    }
}

static int se6_xfer_cs(const u8 *tx, u8 *rx, u32 len) {
    int got = 0;
    u32 st, wc;
    u32 spin = 0;

    if (!g_spi_ready || len == 0 || len > 256) {
        return -1;
    }
    se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
    se_wr(SPI_TX_TRANS_LEN, len);
    se_wr(SPI_RX_TRANS_LEN, len);
    /* Start the command before filling TX FIFO (GENI FIFO mode). */
    se_wr(GENI_M_CMD0, SPI_FULL_DUPLEX);
    for (u32 i = 0; i < len; i += 4) {
        u32 v = 0;
        for (u32 j = 0; j < 4 && i + j < len; j++) {
            v |= (u32)(tx ? tx[i + j] : 0) << (8 * j);
        }
        se_wr(GENI_TX_FIFO, v);
    }
    for (;;) {
        st = se_rd(GENI_M_IRQ_STATUS);
        if (st & M_IRQ_DONE) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            break;
        }
        if (st & M_IRQ_ERRORS) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            return -2;
        }
        if (++spin > 200000) {
            se_wr(GENI_M_IRQ_CLEAR, st);
            return -3;
        }
        touch_delay_us(1);
    }
    wc = se_rd(GENI_RX_FIFO_STATUS) & 0x1ffffffu;
    while ((u32)got < len && (u32)got / 4u < wc) {
        u32 v = se_rd(GENI_RX_FIFO);
        for (u32 j = 0; j < 4 && (u32)got < len; j++) {
            if (rx) {
                rx[got] = (u8)(v >> (8 * j));
            }
            got++;
        }
    }
    return (u32)got == len ? 0 : -4;
}

static int se6_xfer(const u8 *tx, u8 *rx, u32 len) {
    if (!g_spi_ready) {
        return -1;
    }
    if (spi_cs_cmd(SPI_CS_ASSERT) != 0) {
        return -1;
    }
    int ret = se6_xfer_cs(tx, rx, len);
    (void)spi_cs_cmd(SPI_CS_DEASSERT);
    return ret;
}

static int se6_xfer_stream(const u8 *cmd, u32 cmd_len, u8 *rx, u32 rx_len) {
    u8 tx[SPI_STREAM_CHUNK_MAX + 16];
    u8 rxb[SPI_STREAM_CHUNK_MAX + 16];
    u32 fifo_len;
    u32 chunk_max;
    u32 off = 0;
    int ret = 0;

    if (!g_spi_ready || !cmd || cmd_len == 0) {
        return -1;
    }
    fifo_len = (g_spi_fifo_depth - 1) * 4;
    chunk_max = fifo_len;
    if (chunk_max > SPI_STREAM_CHUNK_MAX) {
        chunk_max = SPI_STREAM_CHUNK_MAX;
    }
    if (cmd_len >= fifo_len || cmd_len + chunk_max > sizeof(tx)) {
        return -1;
    }
    if (spi_cs_cmd(SPI_CS_ASSERT) != 0) {
        return -1;
    }
    while (off < rx_len) {
        u32 chunk = rx_len - off;
        u32 data_off;
        u32 xlen;
        if (off == 0) {
            u32 first_max = fifo_len - cmd_len;
            if (first_max > chunk_max) {
                first_max = chunk_max;
            }
            if (chunk > first_max) {
                chunk = first_max;
            }
            data_off = cmd_len;
            xlen = cmd_len + chunk;
        } else {
            if (chunk > chunk_max) {
                chunk = chunk_max;
            }
            data_off = 0;
            xlen = chunk;
        }
        sc_memset(tx, 0, xlen);
        if (off == 0) {
            sc_memcpy(tx, cmd, cmd_len);
        }
        ret = se6_xfer_cs(tx, rxb, xlen);
        if (ret != 0) {
            break;
        }
        if (rx) {
            sc_memcpy(rx + off, rxb + data_off, chunk);
        }
        off += chunk;
    }
    (void)spi_cs_cmd(SPI_CS_DEASSERT);
    return ret;
}

static int spi_init(void) {
    long tlmm = mk_map_device(TLMM_BASE, TLMM_SIZE);
    long se6 = mk_map_device(SE6_BASE, SE6_SIZE);
    long gcc = mk_map_device(GCC_BASE, GCC_SIZE);
    if (tlmm <= 0 || se6 <= 0 || gcc <= 0) {
        sc_log("[touch] mmio map failed tlmm=%ld se6=%ld gcc=%ld\n", tlmm, se6,
               gcc);
        return -1;
    }
    g_tlmm = (volatile u32 *)(unsigned long)tlmm;
    g_se6 = (volatile u32 *)(unsigned long)se6;
    g_gcc = (volatile u32 *)(unsigned long)gcc;

    if (spi_clocks_on() != 0) {
        return -1;
    }
    spi_pins_init();
    if (spi_engine_init() != 0) {
        return -1;
    }
    g_spi_ready = 1;

    /* Internal loopback self-test: verify the TX/RX FIFO path. */
    {
        u8 lb_tx[4] = {0xa5, 0x5a, 0x3c, 0xc3};
        u8 lb_rx[4] = {0, 0, 0, 0};
        se_wr(SPI_LOOPBACK, 1);
        int lb_ret = se6_xfer(lb_tx, lb_rx, 4);
        se_wr(SPI_LOOPBACK, 0);
        if (lb_ret != 0 || lb_rx[0] != 0xa5 || lb_rx[1] != 0x5a ||
            lb_rx[2] != 0x3c || lb_rx[3] != 0xc3) {
            sc_log("[touch] spi6 loopback failed ret=%d rx=%02x %02x %02x %02x\n",
                   lb_ret, lb_rx[0], lb_rx[1], lb_rx[2], lb_rx[3]);
        }
    }
    return 0;
}

/* ---- Himax AHB over SPI -------------------------------------------------- */

static int himax_write_reg8(u8 reg, u8 value) {
    u8 tx[3] = {HIMAX_FUNC_WRITE, reg, value};
    u8 rx[3];
    return se6_xfer(tx, rx, sizeof(tx));
}

static int himax_read_reg8(u8 reg, u8 *value) {
    u8 tx[4] = {HIMAX_FUNC_READ, reg, 0, 0};
    u8 rx[4];
    if (se6_xfer(tx, rx, sizeof(tx)) != 0) {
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
    if (se6_xfer(tx, rx, sizeof(tx)) != 0) {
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
    if (se6_xfer(tx, rx, sizeof(tx)) != 0 ||
        himax_write_reg8(HIMAX_AHB_DIR, 0) != 0 ||
        se6_xfer(rd_tx, rd, sizeof(rd)) != 0) {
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
    if (se6_xfer(tx, rx, sizeof(tx)) != 0) {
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
        if (se6_xfer(tx, rx, sizeof(tx)) != 0) {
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
    return se6_xfer_stream(cmd, sizeof(cmd), buf, (u32)len);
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
    touch_map_to_display(x, y, &lx, &ly);
    sc_usb_input_push_event(SC_INPUT_EVENT_TOUCH, pressure, down ? 1 : 0, lx,
                            ly, 0);
}

/* ---- public entry points ------------------------------------------------- */

int touch_himax_ready(void) {
    return g_touch_ready;
}

int touch_himax_init(void) {
    u32 icid = 0;
    if (g_touch_ready) {
        return 0;
    }
    if (spi_init() != 0) {
        sc_log("[touch] spi6 unavailable\n");
        return -1;
    }
    touch_gpio_setup();
    touch_pin_reset();
    if (himax_bus_wake() != 0) {
        sc_log("[touch] bus wake failed\n");
        g_spi_ready = 0;
        return -1;
    }

    /* Fast path: this panel accepts RAW_OUT_SEL without a second reset. */
    if (ahb_write4(HIMAX_RAW_OUT_SEL_REG, HIMAX_RAW_OUT_SEL_VAL) == 0) {
        touch_delay_us(20000);
        if (himax_raw_ready()) {
            sc_log("[touch] raw mode ready\n");
            g_touch_ready = 1;
            return 0;
        }
    }
    sc_log("[touch] direct raw mode not ready, trying safe mode\n");
    if (himax_enter_safe_mode() != 0) {
        sc_log("[touch] safe mode failed\n");
        g_spi_ready = 0;
        return -1;
    }
    if (ahb_read4(HIMAX_IC_ID_REG, &icid) != 0 || icid != HIMAX_EXPECTED_IC_ID) {
        sc_log("[touch] IC_ID check failed %08x\n", icid);
        g_spi_ready = 0;
        return -1;
    }
    if (ahb_write4(HIMAX_DISABLE_RELOAD_REG, HIMAX_DISABLE_RELOAD_VAL) != 0) {
        sc_log("[touch] disable reload failed\n");
        g_spi_ready = 0;
        return -1;
    }
    if (touch_power_on_init() != 0) {
        sc_log("[touch] power-on init failed\n");
        g_spi_ready = 0;
        return -1;
    }
    if (!himax_raw_ready()) {
        sc_log("[touch] raw frame not ready\n");
        g_spi_ready = 0;
        return -1;
    }
    sc_log("[touch] raw mode ready\n");
    g_touch_ready = 1;
    return 0;
}

void touch_himax_poll(void) {
    static int error_logged;
    static int warmup_frames = 3;
    static int event_logged;
    u32 x = 0, y = 0;
    int mr = 0, mc = 0;

    if (!g_touch_ready) {
        return;
    }
    if (!touch_wait_frame()) {
        return;
    }
    if (himax_event_read(touch_stack, sizeof(touch_stack)) != 0) {
        if (!error_logged) {
            sc_log("[touch] frame read failed\n");
            error_logged = 1;
        }
        touch_delay_us(10000);
        return;
    }
    if (warmup_frames > 0) {
        warmup_frames--;
        return;
    }
    touch_preprocess_frame();
    int maxv = touch_find_peak(&mr, &mc);
    if (maxv < TOUCH_THRESHOLD) {
        if (touch_last.down) {
            touch_push_event(touch_last.x, touch_last.y, 0, 0);
            touch_last.down = 0;
        }
        return;
    }
    touch_centroid(mr, mc, maxv, &x, &y);
    if (!touch_last.down || x != touch_last.x || y != touch_last.y) {
        touch_push_event(x, y, (u32)maxv, 1);
        if (event_logged < 8) {
            int lx = 0, ly = 0;
            touch_map_to_display(x, y, &lx, &ly);
            sc_log("[touch] down raw=%u,%u display=%d,%d pressure=%d\n", x, y,
                   lx, ly, maxv);
            event_logged++;
        }
        touch_last.x = x;
        touch_last.y = y;
        touch_last.down = 1;
    }
}
