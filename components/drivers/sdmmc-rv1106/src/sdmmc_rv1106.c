/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Luckfox Pico Mini (RV1103/RV1106) DesignWare MSHC microSD block driver.
 *
 * Controller: DW MSHC @ 0xffaa0000 (0x4000 window), GIC SPI 52 (INTID 84),
 * 4-bit microSD, IDMAC DMA.  The VFS app maps the controller page at
 * 0x48600000 through aspace_map_device() when built with OA_USER_MODE.
 *
 * The register sequence follows the Rockchip RV1106 Linux/U-Boot DW MMC
 * paths, including the rv1106-specific quirks:
 *   - wait for SDMMC_STATUS bit 2 before each request;
 *   - full controller/FIFO/DMA reset before each request;
 *   - BYTCNT = 0 before write transfers;
 *   - IDMAC write uses an extra 8-byte descriptor after the real data
 *     descriptor (Linux dw_mci_prepare_desc32);
 *   - data completion is signalled by RINTSTS.DATA_OVER and/or IDSTS.TI/RI.
 */

#include "block_ops.h"
#include "string.h"

#if defined(OA_USER_MODE)
#include "runtime.h"
#define SDMMC_BASE 0x48600000UL
#else
#define SDMMC_BASE 0xFFAA0000UL
unsigned long rt_phys(const void *ptr);
#endif

#define SD_SECTOR_SIZE 512UL

/* Register offsets. */
#define SDMMC_CTRL 0x000
#define SDMMC_PWREN 0x004
#define SDMMC_CLKDIV 0x008
#define SDMMC_CLKSRC 0x00C
#define SDMMC_CLKENA 0x010
#define SDMMC_TMOUT 0x014
#define SDMMC_CTYPE 0x018
#define SDMMC_BLKSIZ 0x01C
#define SDMMC_BYTCNT 0x020
#define SDMMC_INTMASK 0x024
#define SDMMC_CMDARG 0x028
#define SDMMC_CMD 0x02C
#define SDMMC_RESP0 0x030
#define SDMMC_RESP1 0x034
#define SDMMC_RESP2 0x038
#define SDMMC_RESP3 0x03C
#define SDMMC_MINTSTS 0x040
#define SDMMC_RINTSTS 0x044
#define SDMMC_STATUS 0x048
#define SDMMC_FIFOTH 0x04C
#define SDMMC_CDETECT 0x050
#define SDMMC_VERID 0x06C
#define SDMMC_HCON 0x070
#define SDMMC_UHS_REG 0x074
#define SDMMC_BMOD 0x080
#define SDMMC_PLDMND 0x084
#define SDMMC_DBADDR 0x088
#define SDMMC_IDSTS 0x08C
#define SDMMC_IDINTEN 0x090
#define SDMMC_CDTHRCTL 0x100

/* CTRL bits. */
#define CTRL_RESET (1u << 0)
#define CTRL_FIFO_RESET (1u << 1)
#define CTRL_DMA_RESET (1u << 2)
#define CTRL_INT_ENABLE (1u << 4)
#define CTRL_DMA_ENABLE (1u << 5)
#define CTRL_USE_IDMAC (1u << 25)
#define CTRL_RESET_ALL (CTRL_RESET | CTRL_FIFO_RESET | CTRL_DMA_RESET)

/* CLKENA bits. */
#define CLKEN_ENABLE (1u << 0)
#define CLKEN_LOW_PWR (1u << 16)

/* CMD bits. */
#define CMD_START (1u << 31)
#define CMD_USE_HOLD_REG (1u << 29)
#define CMD_UPD_CLK (1u << 21)
#define CMD_STOP (1u << 14)
#define CMD_PRV_DAT_WAIT (1u << 13)
#define CMD_DAT_WR (1u << 10)
#define CMD_DATA_EXP (1u << 9)
#define CMD_RESP_CRC (1u << 8)
#define CMD_RESP_LONG (1u << 7)
#define CMD_RESP_EXP (1u << 6)

/* RINTSTS bits. */
#define INT_RESP_ERR (1u << 1)
#define INT_CMD_DONE (1u << 2)
#define INT_DATA_OVER (1u << 3)
#define INT_TXDR (1u << 4)
#define INT_RXDR (1u << 5)
#define INT_RCRC (1u << 6)
#define INT_DCRC (1u << 7)
#define INT_RTO (1u << 8)
#define INT_DRTO (1u << 9)
#define INT_HTO (1u << 10)
#define INT_FRUN (1u << 11)
#define INT_HLE (1u << 12)
#define INT_SBE (1u << 13)
#define INT_ACD (1u << 14)
#define INT_EBE (1u << 15)
#define INT_CMD_ERROR (INT_RESP_ERR | INT_RCRC | INT_RTO)
#define INT_DATA_ERROR \
    (INT_DCRC | INT_DRTO | INT_HTO | INT_FRUN | INT_HLE | INT_SBE | INT_EBE)

/* STATUS bits. */
#define STATUS_RV1106_READY (1u << 2)
#define STATUS_BUSY (1u << 9)
#define STATUS_DMA_REQ (1u << 31)

/* BMOD / IDMAC bits. */
#define BMOD_SWRESET (1u << 0)
#define BMOD_IDMAC_FB (1u << 1)
#define BMOD_IDMAC_EN (1u << 7)
#define IDSTS_TI (1u << 0)
#define IDSTS_RI (1u << 1)
#define IDSTS_NI (1u << 8)
#define IDSTS_CLEAR 0x337u
#define IDINTEN_SET (IDSTS_TI | IDSTS_RI | IDSTS_NI)
#define IDMAC_OWN (1u << 31)
#define IDMAC_DIC (1u << 1)
#define IDMAC_CH (1u << 4)
#define IDMAC_FD (1u << 3)
#define IDMAC_LD (1u << 2)

/* Response type flags. */
#define RSP_NONE 0u
#define RSP_R1 (CMD_RESP_EXP | CMD_RESP_CRC)
#define RSP_R1B (CMD_RESP_EXP | CMD_RESP_CRC)
#define RSP_R2 (CMD_RESP_EXP | CMD_RESP_LONG | CMD_RESP_CRC)
#define RSP_R3 (CMD_RESP_EXP)
#define RSP_R6 (CMD_RESP_EXP | CMD_RESP_CRC)
#define RSP_R7 (CMD_RESP_EXP | CMD_RESP_CRC)

#define SD_POLL_SPIN 5000000U
#define SD_DATA_SPIN 20000000U

/* One 4 KiB-aligned page each keeps rt_phys() single-page/contiguous. */
static unsigned int g_dma_buf[128] __attribute__((aligned(4096)));
static unsigned int g_dma_desc[8] __attribute__((aligned(4096)));

static int g_ready;
static int g_high_capacity;
static int g_bus_width_4;
static unsigned int g_rca;
static unsigned long long g_capacity;
static unsigned int g_resp[4];

static inline unsigned int sd_rd(unsigned int off) {
    return *(volatile unsigned int *)(SDMMC_BASE + off);
}

static inline void sd_wr(unsigned int off, unsigned int value) {
    *(volatile unsigned int *)(SDMMC_BASE + off) = value;
}

static inline void sd_barrier(void) {
#if defined(__arm__) && !defined(__aarch64__)
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
#else
    __asm__ volatile("" ::: "memory");
#endif
}

static void sd_spin(unsigned int loops) {
    for (volatile unsigned int i = 0; i < loops; i++) {
        __asm__ volatile("" ::: "memory");
    }
}

static void sd_delay_ms(unsigned int ms) {
#if defined(OA_USER_MODE)
    for (unsigned int i = 0; i < ms; i++) {
        (void)rt_sleep_ticks(1);
    }
#else
    while (ms--) {
        sd_spin(100000);
    }
#endif
}

static int sd_poll_clear(unsigned int off, unsigned int mask) {
    for (unsigned int i = 0; i < SD_POLL_SPIN; i++) {
        if ((sd_rd(off) & mask) == 0) {
            return 0;
        }
    }
    return -110;
}

static int sd_poll_set(unsigned int off, unsigned int mask) {
    for (unsigned int i = 0; i < SD_POLL_SPIN; i++) {
        if ((sd_rd(off) & mask) != 0) {
            return 0;
        }
    }
    return -110;
}

static void sd_ciu_cmd(unsigned int cmd) {
    sd_wr(SDMMC_CMD, cmd | CMD_START);
    (void)sd_poll_clear(SDMMC_CMD, CMD_START);
}

static void sd_set_clock(unsigned int hz) {
    unsigned int div = 0;
    if (hz > 0 && hz < 24000000U) {
        /* Output = ciu / (2 * div), ciu = 24MHz from CRU board init. */
        div = (24000000U + 2U * hz - 1U) / (2U * hz);
        if (div == 0) {
            div = 1;
        }
        if (div > 0x3FFU) {
            div = 0x3FFU;
        }
    }
    sd_wr(SDMMC_CLKENA, 0);
    sd_wr(SDMMC_CLKSRC, 0);
    sd_ciu_cmd(CMD_PRV_DAT_WAIT | CMD_UPD_CLK);
    sd_wr(SDMMC_CLKDIV, div);
    sd_ciu_cmd(CMD_PRV_DAT_WAIT | CMD_UPD_CLK);
    sd_wr(SDMMC_CLKENA, CLKEN_ENABLE | CLKEN_LOW_PWR);
    sd_ciu_cmd(CMD_PRV_DAT_WAIT | CMD_UPD_CLK);
}

static void sd_controller_reset(void) {
    sd_wr(SDMMC_CTRL, sd_rd(SDMMC_CTRL) | CTRL_RESET_ALL);
    (void)sd_poll_clear(SDMMC_CTRL, CTRL_RESET_ALL);
    sd_wr(SDMMC_RINTSTS, 0xFFFFFFFFu);
    (void)sd_poll_clear(SDMMC_STATUS, STATUS_DMA_REQ);
    sd_wr(SDMMC_CTRL, sd_rd(SDMMC_CTRL) | CTRL_FIFO_RESET);
    (void)sd_poll_clear(SDMMC_CTRL, CTRL_FIFO_RESET | CTRL_DMA_RESET |
                                         CTRL_RESET);
    sd_wr(SDMMC_BMOD, sd_rd(SDMMC_BMOD) | BMOD_SWRESET);
    (void)sd_poll_clear(SDMMC_BMOD, BMOD_SWRESET);
    sd_wr(SDMMC_IDSTS, IDSTS_CLEAR);
    sd_wr(SDMMC_IDINTEN, IDINTEN_SET);
    sd_ciu_cmd(CMD_PRV_DAT_WAIT | CMD_UPD_CLK);
}

/* RV1106 quirk: wait for STATUS bit 2, then reset before every request. */
static void sd_request_begin(void) {
    for (unsigned int i = 0; i < SD_POLL_SPIN; i++) {
        if (sd_rd(SDMMC_STATUS) & STATUS_RV1106_READY) {
            break;
        }
    }
    sd_controller_reset();
}

static int sd_controller_init(void) {
    sd_wr(SDMMC_PWREN, 1);
    sd_controller_reset();
    unsigned int verid = sd_rd(SDMMC_VERID) & 0xFFFFu;
    if (verid >= 0x240Au) {
        sd_wr(SDMMC_CDTHRCTL, 1u | (0x200u << 16));
    }
    sd_wr(SDMMC_TMOUT, 0xFFFFFFFFu);
    sd_wr(SDMMC_INTMASK, 0);
    sd_wr(SDMMC_IDINTEN, 0);
    sd_wr(SDMMC_UHS_REG, 0);
    /* FIFO depth 0x100: msize=128B burst, RX watermark 127, TX 128. */
    sd_wr(SDMMC_FIFOTH, (6u << 28) | (127u << 16) | 128u);
    sd_wr(SDMMC_CTYPE, 0);
    sd_wr(SDMMC_CLKENA, 0);
    sd_wr(SDMMC_CLKSRC, 0);
    sd_set_clock(400000U);
    return 0;
}

static int sd_wait_not_busy(void) {
    for (unsigned int i = 0; i < SD_POLL_SPIN; i++) {
        if ((sd_rd(SDMMC_STATUS) & STATUS_BUSY) == 0) {
            return 0;
        }
    }
    return -110;
}

/* Send a non-data command.  All requests get the RV1106 reset quirk. */
static int sd_send_cmd(unsigned int idx, unsigned int arg,
                       unsigned int resp_flags) {
    sd_request_begin();
    sd_wr(SDMMC_RINTSTS, 0xFFFFFFFFu);
    sd_wr(SDMMC_CMDARG, arg);
    sd_barrier();

    /* Linux dw_mci_prepare_command: only data/stop commands use
     * PRV_DAT_WAIT/STOP; CMD0 and CMD12 are issued as stop-style commands. */
    unsigned int flags = idx | resp_flags | CMD_USE_HOLD_REG | CMD_START;
    if (idx == 0 || idx == 12) {
        flags |= CMD_STOP;
    }
    sd_wr(SDMMC_CMD, flags);
    sd_barrier();

    unsigned int status = 0;
    for (unsigned int i = 0; i < SD_POLL_SPIN; i++) {
        status = sd_rd(SDMMC_RINTSTS);
        if (status & (INT_CMD_DONE | INT_CMD_ERROR)) {
            break;
        }
    }
    sd_wr(SDMMC_RINTSTS, status | 0xFFFFFFFFu);
    if ((status & INT_CMD_ERROR) != 0 || (status & INT_CMD_DONE) == 0) {
        return -5;
    }
    if (resp_flags & CMD_RESP_EXP) {
        if (resp_flags & CMD_RESP_LONG) {
            g_resp[0] = sd_rd(SDMMC_RESP3);
            g_resp[1] = sd_rd(SDMMC_RESP2);
            g_resp[2] = sd_rd(SDMMC_RESP1);
            g_resp[3] = sd_rd(SDMMC_RESP0);
        } else {
            g_resp[0] = sd_rd(SDMMC_RESP0);
            g_resp[1] = 0;
            g_resp[2] = 0;
            g_resp[3] = 0;
        }
    } else {
        g_resp[0] = 0;
    }
    return 0;
}

static int sd_wait_card_ready(void) {
    for (unsigned int i = 0; i < 100000U; i++) {
        if (sd_send_cmd(13, g_rca << 16, RSP_R1) != 0) {
            return -5;
        }
        unsigned int r = g_resp[0];
        unsigned int state = (r >> 9) & 0xFu;
        if ((r & (1u << 8)) != 0 && state == 4u /* TRAN */) {
            return 0;
        }
        sd_delay_ms(1);
    }
    return -110;
}

static unsigned long long sd_parse_capacity(void) {
    unsigned int csd0 = g_resp[0];
    unsigned int csd1 = g_resp[1];
    unsigned int csd2 = g_resp[2];
    (void)csd0;
    if (g_high_capacity) {
        unsigned long long csize =
            (unsigned long long)(csd1 & 0x3Fu) << 16 |
            (unsigned long long)((csd2 >> 16) & 0xFFFFu);
        return (csize + 1ULL) * 1024ULL; /* 512 KiB units -> sectors */
    }
    unsigned long long csize =
        (unsigned long long)(csd1 & 0x3FFu) << 2 |
        (unsigned long long)((csd2 >> 30) & 0x3u);
    unsigned int cmult = (csd2 >> 15) & 0x7u;
    unsigned int read_bl_len = 1u << ((csd1 >> 16) & 0xFu);
    unsigned long long bytes =
        (csize + 1ULL) * (1ULL << (cmult + 2u)) * read_bl_len;
    return bytes / SD_SECTOR_SIZE;
}

static int sd_card_init(void) {
    g_high_capacity = 0;
    g_bus_width_4 = 0;
    g_rca = 0;
    g_capacity = 0;

    sd_controller_init();
    sd_delay_ms(10);

    /* CMD0: idle state. */
    if (sd_send_cmd(0, 0, RSP_NONE) != 0) {
        return -1;
    }
    sd_delay_ms(2);

    int sd_v2 = 0;
    if (sd_send_cmd(8, 0x1AAu, RSP_R7) == 0 &&
        (g_resp[0] & 0xFFu) == 0xAAu) {
        sd_v2 = 1;
    }

    unsigned int ocr_arg = 0x00FF8000u | (sd_v2 ? 0x40000000u : 0u);
    int ready = 0;
    for (int i = 0; i < 1000; i++) {
        if (sd_send_cmd(55, 0, RSP_R1) != 0) {
            return -1;
        }
        if (sd_send_cmd(41, ocr_arg, RSP_R3) == 0 &&
            (g_resp[0] & 0x80000000u) != 0) {
            ready = 1;
            break;
        }
        sd_delay_ms(1);
    }
    if (!ready) {
        return -1;
    }
    g_high_capacity = (g_resp[0] & 0x40000000u) != 0;

    if (sd_send_cmd(2, 0, RSP_R2) != 0) {
        return -1;
    }
    if (sd_send_cmd(3, 0, RSP_R6) != 0) {
        return -1;
    }
    g_rca = (g_resp[0] >> 16) & 0xFFFFu;
    if (g_rca == 0) {
        return -1;
    }
    if (sd_send_cmd(9, g_rca << 16, RSP_R2) != 0) {
        return -1;
    }
    g_capacity = sd_parse_capacity();
    if (g_capacity == 0) {
        return -1;
    }

    if (sd_send_cmd(7, g_rca << 16, RSP_R1B) != 0) {
        return -1;
    }
    if (!g_high_capacity) {
        (void)sd_send_cmd(16, SD_SECTOR_SIZE, RSP_R1);
    }

    /* Switch to 4-bit bus if the card accepts ACMD6. */
    if (sd_send_cmd(55, g_rca << 16, RSP_R1) == 0 &&
        sd_send_cmd(6, 2, RSP_R1) == 0) {
        g_bus_width_4 = 1;
    }

    /* Transfer clock 24MHz; SD default speed is up to 25MHz. */
    sd_set_clock(24000000U);
    sd_wr(SDMMC_CTYPE, g_bus_width_4 ? 1u : 0u);
    sd_barrier();
    if (sd_wait_card_ready() != 0) {
        return -1;
    }
    return 0;
}

/*
 * Prepare IDMAC descriptors for one 512-byte block.
 * Linux RV1106 write quirk: after the real descriptor add a second
 * descriptor with count 8 reusing the same buffer and mark it last.
 */
static int sd_prepare_dma(unsigned long buf_pa, unsigned int desc_pa,
                          int write) {
    volatile unsigned int *d = (volatile unsigned int *)g_dma_desc;
    for (int i = 0; i < 8; i++) {
        d[i] = 0;
    }
    if (!write) {
        /* Single block read: OWN|FD|LD, DIC/CH cleared like Linux
         * dw_mci_prepare_desc32 after its final descriptor fixup. */
        d[0] = IDMAC_OWN | IDMAC_FD | IDMAC_LD;
        d[1] = SD_SECTOR_SIZE;
        d[2] = (unsigned int)buf_pa;
        d[3] = (unsigned int)desc_pa;
        return 0;
    }
    /* Real block descriptor (OWN|DIC|CH|FD), then the RV1106 write quirk
     * tail descriptor (count 8, same buffer) marked last with OWN|LD. */
    d[0] = IDMAC_OWN | IDMAC_DIC | IDMAC_CH | IDMAC_FD;
    d[1] = SD_SECTOR_SIZE;
    d[2] = (unsigned int)buf_pa;
    d[3] = (unsigned int)(desc_pa + 16u);
    d[4] = IDMAC_OWN | IDMAC_LD;
    d[5] = 8u;
    d[6] = (unsigned int)buf_pa;
    d[7] = (unsigned int)desc_pa;
    return 0;
}

static int sd_transfer(unsigned int lba, unsigned int *sector, int write) {
    /* Touch pages so demand paging installs them before rt_phys().  The
     * volatile accesses keep the compiler from eliding these faults. */
    *(volatile unsigned int *)g_dma_desc =
        *(volatile unsigned int *)g_dma_desc;
    if (write) {
        *(volatile unsigned int *)g_dma_buf = *(volatile unsigned int *)g_dma_buf;
        memcpy((void *)g_dma_buf, sector, SD_SECTOR_SIZE);
    } else {
        *(volatile unsigned int *)g_dma_buf = 0;
    }
    long buf_pa = rt_phys((const void *)g_dma_buf);
    long desc_pa = rt_phys((const void *)g_dma_desc);
    if (buf_pa <= 0 || desc_pa <= 0) {
        return -5;
    }
    sd_prepare_dma((unsigned long)buf_pa, (unsigned long)desc_pa, write);
    sd_barrier();

    sd_request_begin();
    sd_wr(SDMMC_RINTSTS, 0xFFFFFFFFu);
    sd_wr(SDMMC_TMOUT, 0xFFFFFFFFu);
    sd_wr(SDMMC_CTYPE, g_bus_width_4 ? 1u : 0u);
    sd_wr(SDMMC_BLKSIZ, SD_SECTOR_SIZE);
    sd_wr(SDMMC_BYTCNT, write ? 0u : SD_SECTOR_SIZE);
    sd_wr(SDMMC_IDSTS, IDSTS_CLEAR);
    sd_wr(SDMMC_IDINTEN, IDINTEN_SET);
    sd_wr(SDMMC_DBADDR, (unsigned int)desc_pa);
    sd_barrier();

    sd_wr(SDMMC_CTRL,
          (sd_rd(SDMMC_CTRL) & ~CTRL_RESET_ALL) |
              CTRL_USE_IDMAC | CTRL_DMA_ENABLE);
    sd_barrier();
    sd_wr(SDMMC_BMOD, BMOD_IDMAC_FB | BMOD_IDMAC_EN);
    sd_barrier();
    sd_wr(SDMMC_PLDMND, 1);

    unsigned int arg = g_high_capacity ? lba : lba * SD_SECTOR_SIZE;
    unsigned int cmd = (write ? 24u : 17u) | RSP_R1 | CMD_DATA_EXP |
                       CMD_PRV_DAT_WAIT | CMD_USE_HOLD_REG | CMD_START;
    if (write) {
        cmd |= CMD_DAT_WR;
    }
    sd_wr(SDMMC_CMDARG, arg);
    sd_barrier();
    (void)sd_wait_not_busy();
    sd_wr(SDMMC_CMD, cmd);
    sd_barrier();

    int cmd_done = 0;
    int data_done = 0;
    unsigned int last_status = 0;
    for (unsigned int spin = 0; spin < SD_DATA_SPIN; spin++) {
        unsigned int st = sd_rd(SDMMC_RINTSTS);
        unsigned int ids = sd_rd(SDMMC_IDSTS);
        last_status = st;
        if (!cmd_done && (st & INT_CMD_DONE)) {
            cmd_done = 1;
        }
        if (write && (ids & (IDSTS_TI | IDSTS_RI))) {
            data_done = 1;
        }
        if (st & INT_DATA_OVER) {
            data_done = 1;
        }
        if (st & INT_CMD_ERROR) {
            break;
        }
        if (!(write && data_done) && (st & INT_DATA_ERROR)) {
            break;
        }
        if (cmd_done && data_done) {
            break;
        }
    }
    sd_wr(SDMMC_IDSTS, IDSTS_CLEAR);
    sd_wr(SDMMC_RINTSTS, 0xFFFFFFFFu);
    sd_wr(SDMMC_CTRL, sd_rd(SDMMC_CTRL) & ~CTRL_DMA_ENABLE);
    sd_barrier();
    if (!cmd_done || !data_done) {
        (void)last_status;
        return -5;
    }
    if (!write) {
        memcpy(sector, (const void *)g_dma_buf, SD_SECTOR_SIZE);
        return 0;
    }
    if (sd_wait_card_ready() != 0) {
        return -5;
    }
    return 0;
}

static int sdmmc_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_ready) {
        return 0;
    }
    if (sd_card_init() != 0) {
        return -2;
    }
    g_ready = 1;
    return 0;
}

static unsigned long long sdmmc_capacity_instance(int instance) {
    return instance == 0 && g_ready ? g_capacity : 0;
}

static int sdmmc_read_instance(int instance, unsigned long long lba,
                               unsigned int count, unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || count == 0) {
        return -22;
    }
    if (lba + count > g_capacity) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (sd_transfer((unsigned int)(lba + i),
                        (unsigned int *)(buf + (unsigned long)i * SD_SECTOR_SIZE),
                        0) != 0) {
            return -5;
        }
    }
    return 0;
}

static int sdmmc_write_instance(int instance, unsigned long long lba,
                                unsigned int count, const unsigned char *buf) {
    if (instance != 0 || !g_ready || !buf || count == 0) {
        return -22;
    }
    if (lba + count > g_capacity) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        unsigned int sector[SD_SECTOR_SIZE / sizeof(unsigned int)];
        memcpy(sector, buf + (unsigned long)i * SD_SECTOR_SIZE,
               SD_SECTOR_SIZE);
        if (sd_transfer((unsigned int)(lba + i), sector, 1) != 0) {
            return -5;
        }
    }
    return 0;
}

static int sdmmc_flush_instance(int instance) {
    return instance == 0 && g_ready ? 0 : -1;
}

const oa_block_ops_t sdmmc_rv1106_ops = {
    .init = sdmmc_init_instance,
    .capacity = sdmmc_capacity_instance,
    .read = sdmmc_read_instance,
    .write = sdmmc_write_instance,
    .flush = sdmmc_flush_instance,
};

#ifndef OA_BLOCK_OPS_ONLY
#define SDMMC_HANDLES 2

static int g_handle_used[SDMMC_HANDLES];

int block_open(const char *name) {
    (void)name;
    if (sdmmc_rv1106_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < SDMMC_HANDLES; i++) {
        if (!g_handle_used[i]) {
            g_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    g_handle_used[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return 0;
    }
    return sdmmc_rv1106_ops.capacity(0);
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_rv1106_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_rv1106_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_rv1106_ops.flush(0);
}
#endif
