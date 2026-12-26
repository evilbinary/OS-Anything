/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP QUPv3 SPI6 (serial engine 6 @ 0x00998000) GENI FIFO-polled
 * driver.  Ported from YiYiYa duck/modules/spi/sc8280xp.c: GCC QUP0 clock
 * vote, no SE6_CMD/CFG/RCTR writes, default GENI source /2, manual CS via
 * M_CMD0 CS_ASSERT/CS_DEASSERT opcodes.
 */

#include "spi6_sc8280xp.h"

#include "mk.h"
#include "tlmm_gpio_sc8280xp.h"
#include "touch_himax_log.h"
#include "touch_himax.h"

typedef unsigned char u8;
typedef unsigned int u32;

#define SE6_BASE 0x00998000UL
#define SE6_SIZE 0x00004000UL
#define GCC_BASE 0x00100000UL
#define GCC_SIZE 0x00060000UL

#define GCC_VOTE_OFF 0x52008u
#define GCC_SE6_CBCR_OFF 0x17864u
#define GCC_CLOCK_OFF (1u << 31)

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

static volatile u32 *g_se6;
static volatile u32 *g_gcc;
static int g_spi_ready;
static u32 g_spi_fifo_depth;
static u32 g_spi_rx_fifo_depth;

static void spi_delay_us(u32 us) {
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
        spi_delay_us(10);
    }
    touch_himax_log("[touch] gcc se6 branch stayed off\n");
    return -1;
}

static void spi_pins_init(void) {
    /* MISO 154 / MOSI 155 / CLK 156 / CS 157 -> qup6 (func 1). */
    tlmm_gpio_sc8280xp_config(154, TLMM_GPIO_FUNC_ALTF1);
    tlmm_gpio_sc8280xp_config(155, TLMM_GPIO_FUNC_ALTF1);
    tlmm_gpio_sc8280xp_config(156, TLMM_GPIO_FUNC_ALTF1);
    tlmm_gpio_sc8280xp_config(157, TLMM_GPIO_FUNC_ALTF1);
    tlmm_gpio_sc8280xp_pull(154, TLMM_GPIO_PULL_DOWN);
    tlmm_gpio_sc8280xp_pull(155, TLMM_GPIO_PULL_NONE);
    tlmm_gpio_sc8280xp_pull(156, TLMM_GPIO_PULL_NONE);
    tlmm_gpio_sc8280xp_pull(157, TLMM_GPIO_PULL_NONE);
}

static int spi_engine_init(void) {
    u32 rev = se_rd(GENI_FW_REVISION_RO);
    u32 fifo;
    if (((rev >> 8) & 0xff) != 1) {
        touch_himax_log("[touch] spi6 not a SPI engine rev=%08x\n", rev);
        return -1;
    }
    if (se_rd(GENI_IF_DISABLE_RO) & 1u) {
        touch_himax_log("[touch] spi6 fifo interface disabled\n");
        return -1;
    }
    fifo = (se_rd(SE_HW_PARAM_0) >> 16) & 0x3f;
    g_spi_fifo_depth = fifo;
    g_spi_rx_fifo_depth = (se_rd(SE_HW_PARAM_1) >> 16) & 0x3f;
    if (fifo < 4 || g_spi_rx_fifo_depth < 4) {
        touch_himax_log("[touch] spi6 fifo depth invalid tx=%u rx=%u\n", fifo,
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
        spi_delay_us(50);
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
        spi_delay_us(1);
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

int spi6_sc8280xp_xfer(const unsigned char *tx, unsigned char *rx,
                       unsigned int len) {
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

static int se6_stream_rx(u8 *rx, u32 cmd_len, u32 rx_len, u32 total,
                         u32 *rx_pos) {
    u32 st = se_rd(GENI_RX_FIFO_STATUS);
    u32 words = st & 0x1ffffffu;
    u32 tail = 4;
    if (words > g_spi_rx_fifo_depth) {
        return -1;
    }
    if ((st & (1u << 31)) && words) {
        u32 valid = (st >> 28) & 7u;
        if (valid && valid < 4) {
            tail = valid;
        }
    }
    while (words) {
        u32 v = se_rd(GENI_RX_FIFO);
        u32 take = (words == 1) ? tail : 4u;
        for (u32 j = 0; j < take && *rx_pos < total; j++) {
            u32 idx = *rx_pos + j;
            if (rx && idx >= cmd_len && idx < cmd_len + rx_len) {
                rx[idx - cmd_len] = (u8)(v >> (8u * j));
            }
        }
        *rx_pos += take;
        if (*rx_pos > total) {
            *rx_pos = total;
        }
        words--;
    }
    return 0;
}

/* One SPI command spans the whole report so the engine streams the 5 KiB
 * FIFO continuously instead of paying a command setup and IPC yield per 56
 * bytes.  Keeping the clock running also avoids gluing torn records together
 * from many CS-separated chunks. */
static int se6_xfer_stream_cs(const u8 *cmd, u32 cmd_len, u8 *rx,
                              u32 rx_len) {
    u32 total = cmd_len + rx_len;
    u32 total_words = (total + 3u) / 4u;
    u32 tx_words = 0;
    u32 rx_pos = 0;
    u32 spin = 0;

    if (!g_spi_ready || !cmd || !rx || cmd_len == 0 || rx_len == 0 ||
        total > 16384u) {
        return -1;
    }
    se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
    se_wr(SPI_TX_TRANS_LEN, total);
    se_wr(SPI_RX_TRANS_LEN, total);
    se_wr(GENI_M_CMD0, SPI_FULL_DUPLEX);
    for (;;) {
        u32 used = se_rd(GENI_TX_FIFO_STATUS) & 0xfffffffu;
        if (used > g_spi_fifo_depth) {
            se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
            return -2;
        }
        u32 room = g_spi_fifo_depth - used;
        while (room > 0 && tx_words < total_words) {
            u32 v = 0;
            for (u32 j = 0; j < 4; j++) {
                u32 idx = tx_words * 4u + j;
                if (idx < cmd_len) {
                    v |= (u32)cmd[idx] << (8u * j);
                }
            }
            se_wr(GENI_TX_FIFO, v);
            tx_words++;
            room--;
        }
        if (se6_stream_rx(rx, cmd_len, rx_len, total, &rx_pos) != 0) {
            se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
            return -4;
        }
        u32 irq = se_rd(GENI_M_IRQ_STATUS);
        if (irq & M_IRQ_ERRORS) {
            se_wr(GENI_M_IRQ_CLEAR, irq);
            return -3;
        }
        if (irq & M_IRQ_DONE) {
            se_wr(GENI_M_IRQ_CLEAR, irq);
            break;
        }
        if (++spin > 2000000u) {
            se_wr(GENI_M_IRQ_CLEAR, 0xffffffffu);
            return -5;
        }
    }
    for (u32 settle = 0; settle < 2000u && rx_pos < total; settle++) {
        if (se6_stream_rx(rx, cmd_len, rx_len, total, &rx_pos) != 0) {
            return -4;
        }
        if (rx_pos < total) {
            spi_delay_us(1);
        }
    }
    return rx_pos >= total ? 0 : -6;
}

int spi6_sc8280xp_xfer_stream(const unsigned char *cmd, unsigned int cmd_len,
                              unsigned char *rx, unsigned int rx_len) {
    if (spi_cs_cmd(SPI_CS_ASSERT) != 0) {
        return -1;
    }
    int ret = se6_xfer_stream_cs(cmd, cmd_len, rx, rx_len);
    (void)spi_cs_cmd(SPI_CS_DEASSERT);
    return ret;
}

int spi6_sc8280xp_init(void) {
    if (g_spi_ready) {
        return 0;
    }
    long se6 = mk_map_device(SE6_BASE, SE6_SIZE);
    long gcc = mk_map_device(GCC_BASE, GCC_SIZE);
    if (se6 <= 0 || gcc <= 0) {
        touch_himax_log("[touch] mmio map failed se6=%ld gcc=%ld\n", se6, gcc);
        return -1;
    }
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
        int lb_ret = spi6_sc8280xp_xfer(lb_tx, lb_rx, 4);
        se_wr(SPI_LOOPBACK, 0);
        if (lb_ret != 0 || lb_rx[0] != 0xa5 || lb_rx[1] != 0x5a ||
            lb_rx[2] != 0x3c || lb_rx[3] != 0xc3) {
            touch_himax_log(
                "[touch] spi6 loopback failed ret=%d rx=%02x %02x %02x %02x\n",
                lb_ret, lb_rx[0], lb_rx[1], lb_rx[2], lb_rx[3]);
        }
    }
    return 0;
}
