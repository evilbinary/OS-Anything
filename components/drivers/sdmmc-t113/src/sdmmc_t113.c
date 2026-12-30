/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Allwinner T113-S3 (MangoPi MQ-Dual) SMHC0 microSD block driver.
 *
 * Controller: Allwinner SMHC @ 0x04020000, 4-bit microSD, PIO FIFO mode
 * (no DMA).  The module clock is programmed through the T113 CCU register
 * 0x02001830 (M/N divider, OSC24M source); during card identification the
 * driver selects 400 kHz and then switches to 24 MHz.  The VFS EL0 process
 * maps the controller page at 0x48600000 through aspace_map_device() and
 * maps the CCU page on demand with rt_map_device().
 *
 * Register/clock sequence follows the tested T113 MangoPi bring-up code:
 *   - GCTL soft/fifo/dma reset, HWRST card reset, RINT clear;
 *   - CCU SMHC0 clock enabled/deasserted by board init (oa_board_init);
 *   - SAMP_DL.SW_EN set before enabling the card clock on NCAT2;
 *   - data commands clear only COMMAND_DONE, leaving DATA_OVER for the
 *     FIFO read/write completion loop;
 *   - PIO accesses are CPU loads/stores, so no cache maintenance is needed.
 */

#include "block_ops.h"
#include "string.h"

#if defined(OA_USER_MODE)
#include "runtime.h"
#define SDMMC_BASE 0x48600000UL
#define CCU_BASE_PA 0x02001000UL
#else
#define SDMMC_BASE 0x04020000UL
#define CCU_BASE_PA 0x02001000UL
#endif

#define SD_SECTOR_SIZE 512UL
#define SD_CCU_SMHC0 0x0830UL
#define SD_CCU_PAGE_SIZE 0x1000UL

/* Register offsets. */
#define SD_GCTL 0x000
#define SD_CKCR 0x004
#define SD_TMOR 0x008
#define SD_BWDR 0x00C
#define SD_BKSR 0x010
#define SD_BYCR 0x014
#define SD_CMDR 0x018
#define SD_CAGR 0x01C
#define SD_RESP0 0x020
#define SD_RESP1 0x024
#define SD_RESP2 0x028
#define SD_RESP3 0x02C
#define SD_IMKR 0x030
#define SD_MISR 0x034
#define SD_RISR 0x038
#define SD_STAR 0x03C
#define SD_FWLR 0x040
#define SD_FUNS 0x044
#define SD_A12A 0x058
#define SD_NTSR 0x05C
#define SD_SDBG 0x060
#define SD_HWRST 0x078
#define SD_DMAC 0x080
#define SD_DLBA 0x084
#define SD_IDST 0x088
#define SD_IDIE 0x08C
#define SD_THLDC 0x100
#define SD_SAMP_DL 0x144
#define SD_FIFO 0x200

/* Global control bits. */
#define SDXC_SOFT_RESET (1u << 0)
#define SDXC_FIFO_RESET (1u << 1)
#define SDXC_DMA_RESET (1u << 2)
#define SDXC_ACCESS_BY_AHB (1u << 31)
#define SDXC_HARDWARE_RESET (SDXC_SOFT_RESET | SDXC_FIFO_RESET | SDXC_DMA_RESET)

/* Clock control bits. */
#define SDXC_CARD_CLOCK_ON (1u << 16)
#define SDXC_LOW_POWER_ON (1u << 17)

/* Bus width values. */
#define SDXC_WIDTH1 0u
#define SDXC_WIDTH4 1u

/* Command bits. */
#define SDXC_RESP_EXPIRE (1u << 6)
#define SDXC_LONG_RESPONSE (1u << 7)
#define SDXC_CHECK_RESPONSE_CRC (1u << 8)
#define SDXC_DATA_EXPIRE (1u << 9)
#define SDXC_WRITE (1u << 10)
#define SDXC_SEND_AUTO_STOP (1u << 12)
#define SDXC_WAIT_PRE_OVER (1u << 13)
#define SDXC_SEND_INIT_SEQUENCE (1u << 15)
#define SDXC_UPCLK_ONLY (1u << 21)
#define SDXC_START (1u << 31)

/* Raw interrupt bits. */
#define SDXC_COMMAND_DONE (1u << 2)
#define SDXC_DATA_OVER (1u << 3)
#define SDXC_RESP_ERROR (1u << 1)
#define SDXC_RESP_CRC_ERROR (1u << 6)
#define SDXC_DATA_CRC_ERROR (1u << 7)
#define SDXC_RESP_TIMEOUT (1u << 8)
#define SDXC_DATA_TIMEOUT (1u << 9)
#define SDXC_FIFO_RUN_ERROR (1u << 11)
#define SDXC_HARDWARE_LOCKED (1u << 12)
#define SDXC_START_BIT_ERROR (1u << 13)
#define SDXC_END_BIT_ERROR (1u << 15)
#define SDXC_INTERRUPT_ERROR_BIT                                      \
    (SDXC_RESP_ERROR | SDXC_RESP_CRC_ERROR | SDXC_DATA_CRC_ERROR |   \
     SDXC_RESP_TIMEOUT | SDXC_DATA_TIMEOUT | SDXC_FIFO_RUN_ERROR |   \
     SDXC_HARDWARE_LOCKED | SDXC_START_BIT_ERROR | SDXC_END_BIT_ERROR)

/* Status bits. */
#define SDXC_FIFO_EMPTY (1u << 2)
#define SDXC_FIFO_FULL (1u << 3)
#define SDXC_CARD_DATA_BUSY (1u << 9)

/* Response type flags. */
#define RESP_PRESENT (1u << 0)
#define RESP_136 (1u << 1)
#define RESP_CRC (1u << 2)
#define RESP_BUSY (1u << 3)

#define RSP_NONE 0u
#define RSP_R1 (RESP_PRESENT | RESP_CRC)
#define RSP_R1B (RESP_PRESENT | RESP_CRC | RESP_BUSY)
#define RSP_R2 (RESP_PRESENT | RESP_136 | RESP_CRC)
#define RSP_R3 (RESP_PRESENT)
#define RSP_R6 (RESP_PRESENT | RESP_CRC)
#define RSP_R7 (RESP_PRESENT | RESP_CRC)

#define SD_COMMAND_SPIN 0x400000U
#define SD_DATA_SPIN 0x400000U
#define SD_STATE_SPIN 0x100000U

static unsigned long g_ccu_base = CCU_BASE_PA;
static int g_ccu_mapped;
static int g_ready;
static int g_high_capacity;
static int g_bus_width_4;
static unsigned int g_rca;
static unsigned long long g_capacity;
static unsigned int g_resp[4];
static unsigned int g_csd[4];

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
    while (ms--) {
        sd_spin(300000);
    }
}

static void sd_delay_us(unsigned int us) {
    sd_spin(us * 300u);
}

static int sd_map_ccu(void) {
#if defined(OA_USER_MODE)
    if (!g_ccu_mapped) {
        long mapped = rt_map_device(CCU_BASE_PA, SD_CCU_PAGE_SIZE);
        if (mapped <= 0) {
            return -1;
        }
        g_ccu_base = (unsigned long)mapped;
        g_ccu_mapped = 1;
    }
#else
    g_ccu_base = CCU_BASE_PA;
#endif
    return 0;
}

static void sd_hw_reset(void) {
    sd_wr(SD_GCTL, SDXC_HARDWARE_RESET);
    sd_delay_us(1000);
    sd_wr(SD_HWRST, 0);
    sd_delay_us(20);
    sd_wr(SD_HWRST, 1);
    sd_delay_us(300);
    sd_wr(SD_RISR, 0xFFFFFFFFu);
}

static int sd_update_clock(void) {
    unsigned int cmd = SDXC_START | SDXC_UPCLK_ONLY | SDXC_WAIT_PRE_OVER;
    sd_wr(SD_CMDR, cmd);
    for (unsigned int i = 0; i < SD_COMMAND_SPIN; i++) {
        if ((sd_rd(SD_CMDR) & SDXC_START) == 0) {
            sd_wr(SD_RISR, 0xFFFFFFFFu);
            return 0;
        }
    }
    return -1;
}

/* Program SMHC0 module clock from OSC24M (CCU 0x830: SRC[26:24],
 * N[9:8] predivider, M[3:0] one-based divider, EN[31]). */
static int sd_ccu_set_clock(unsigned int hz) {
    unsigned int in_freq = 24000000u;
    if (hz == 0) {
        return -1;
    }
    unsigned int div = (in_freq + hz - 1u) / hz;
    if (div == 0) {
        div = 1;
    }
    unsigned int prediv = 0;
    while (div > 16u) {
        prediv++;
        if (prediv > 3u) {
            return -1;
        }
        div = (div + 1u) / 2u;
    }
    unsigned int val = (1u << 31) | ((prediv & 3u) << 8) |
                       ((div - 1u) & 0xFu);
    volatile unsigned int *reg =
        (volatile unsigned int *)(g_ccu_base + SD_CCU_SMHC0);
    *reg = val;
    sd_barrier();
    return 0;
}

static int sd_set_clock(unsigned int hz) {
    unsigned int rval = sd_rd(SD_CKCR);
    rval &= ~(SDXC_CARD_CLOCK_ON | 0xFFu);
    sd_wr(SD_CKCR, rval);
    if (sd_update_clock() != 0) {
        return -1;
    }
    if (sd_ccu_set_clock(hz) != 0) {
        return -1;
    }
    /* T113/D1 NCAT2: software sampling delay must be enabled, otherwise
     * data reads may fail CRC after commands succeed. */
    sd_wr(SD_SAMP_DL, 1u << 7);
    rval = sd_rd(SD_CKCR);
    rval &= ~0xFFu;
    rval |= SDXC_CARD_CLOCK_ON | SDXC_LOW_POWER_ON;
    sd_wr(SD_CKCR, rval);
    return sd_update_clock();
}

static void sd_store_response(unsigned int resp_flags) {
    if (resp_flags & RESP_PRESENT) {
        if (resp_flags & RESP_136) {
            g_resp[0] = sd_rd(SD_RESP3);
            g_resp[1] = sd_rd(SD_RESP2);
            g_resp[2] = sd_rd(SD_RESP1);
            g_resp[3] = sd_rd(SD_RESP0);
        } else {
            g_resp[0] = sd_rd(SD_RESP0);
            g_resp[1] = 0;
            g_resp[2] = 0;
            g_resp[3] = 0;
        }
    } else {
        g_resp[0] = 0;
        g_resp[1] = 0;
        g_resp[2] = 0;
        g_resp[3] = 0;
    }
}

static int sd_send_cmd(unsigned int idx, unsigned int arg,
                       unsigned int resp_flags) {
    unsigned int cmdval = SDXC_START;
    if (idx == 0) {
        cmdval |= SDXC_SEND_INIT_SEQUENCE;
    }
    if (resp_flags & RESP_PRESENT) {
        cmdval |= SDXC_RESP_EXPIRE;
    }
    if (resp_flags & RESP_136) {
        cmdval |= SDXC_LONG_RESPONSE;
    }
    if (resp_flags & RESP_CRC) {
        cmdval |= SDXC_CHECK_RESPONSE_CRC;
    }

    sd_wr(SD_CAGR, arg);
    sd_wr(SD_CMDR, cmdval | idx);
    sd_barrier();

    unsigned int status = 0;
    int done = 0;
    for (unsigned int i = 0; i < SD_COMMAND_SPIN; i++) {
        status = sd_rd(SD_RISR);
        if (status & SDXC_INTERRUPT_ERROR_BIT) {
            break;
        }
        if (status & SDXC_COMMAND_DONE) {
            done = 1;
            break;
        }
    }
    if (!done) {
        (void)status;
        sd_wr(SD_GCTL, SDXC_HARDWARE_RESET);
        sd_wr(SD_RISR, 0xFFFFFFFFu);
        return -1;
    }

    if (resp_flags & RESP_BUSY) {
        int ready = 0;
        for (unsigned int i = 0; i < SD_COMMAND_SPIN; i++) {
            if ((sd_rd(SD_STAR) & SDXC_CARD_DATA_BUSY) == 0) {
                ready = 1;
                break;
            }
        }
        if (!ready) {
            sd_wr(SD_GCTL, SDXC_HARDWARE_RESET);
            sd_wr(SD_RISR, 0xFFFFFFFFu);
            return -1;
        }
    }

    sd_store_response(resp_flags);
    sd_wr(SD_RISR, 0xFFFFFFFFu);
    return 0;
}

/* Wait for a data-command COMMAND_DONE and return the raw status word.
 * Only COMMAND_DONE is cleared here because DATA_OVER can be set in the
 * same read and is consumed by the FIFO completion wait. */
static int sd_wait_card_ready(void);

static int sd_start_data_cmd(unsigned int idx, unsigned int arg, int write) {
    unsigned int cmdval = SDXC_START | SDXC_RESP_EXPIRE | SDXC_CHECK_RESPONSE_CRC |
                          SDXC_DATA_EXPIRE | SDXC_WAIT_PRE_OVER;
    if (write) {
        cmdval |= SDXC_WRITE;
    }
    sd_wr(SD_BKSR, SD_SECTOR_SIZE);
    sd_wr(SD_BYCR, SD_SECTOR_SIZE);
    sd_wr(SD_CAGR, arg);
    sd_wr(SD_GCTL, sd_rd(SD_GCTL) | SDXC_ACCESS_BY_AHB);
    sd_wr(SD_CMDR, cmdval | idx);
    sd_barrier();

    unsigned int status = 0;
    int done = 0;
    for (unsigned int i = 0; i < SD_COMMAND_SPIN; i++) {
        status = sd_rd(SD_RISR);
        if (status & SDXC_INTERRUPT_ERROR_BIT) {
            break;
        }
        if (status & SDXC_COMMAND_DONE) {
            done = 1;
            break;
        }
    }
    if (!done) {
        (void)status;
        sd_wr(SD_GCTL, SDXC_HARDWARE_RESET);
        sd_wr(SD_RISR, 0xFFFFFFFFu);
        return -1;
    }
    sd_wr(SD_RISR, SDXC_COMMAND_DONE);
    g_resp[0] = sd_rd(SD_RESP0);
    g_resp[1] = 0;
    g_resp[2] = 0;
    g_resp[3] = 0;
    return 0;
}

static int sd_finish_data(int write) {
    unsigned int status = 0;
    int done = 0;
    for (unsigned int i = 0; i < SD_DATA_SPIN; i++) {
        status = sd_rd(SD_RISR);
        if (status & SDXC_INTERRUPT_ERROR_BIT) {
            break;
        }
        if (status & SDXC_DATA_OVER) {
            done = 1;
            break;
        }
    }
    sd_wr(SD_GCTL, sd_rd(SD_GCTL) | SDXC_FIFO_RESET);
    sd_wr(SD_RISR, 0xFFFFFFFFu);
    if (!done || (status & SDXC_INTERRUPT_ERROR_BIT) != 0) {
        if (write) {
            sd_wr(SD_GCTL, sd_rd(SD_GCTL) | SDXC_FIFO_RESET);
            sd_wr(SD_RISR, 0xFFFFFFFFu);
        }
        return -1;
    }
    return 0;
}

static int sd_read_block(unsigned int lba, unsigned int *buf) {
    if (g_high_capacity) {
        if (sd_start_data_cmd(17, lba, 0) != 0) {
            return -1;
        }
    } else {
        if (sd_start_data_cmd(17, lba * SD_SECTOR_SIZE, 0) != 0) {
            return -1;
        }
    }
    unsigned int words = SD_SECTOR_SIZE / 4u;
    for (unsigned int i = 0; i < words; i++) {
        int have_data = 0;
        unsigned int status = 0;
        for (unsigned int spin = 0; spin < SD_DATA_SPIN; spin++) {
            status = sd_rd(SD_STAR);
            if ((status & SDXC_FIFO_EMPTY) == 0) {
                have_data = 1;
                break;
            }
            if ((sd_rd(SD_RISR) & SDXC_INTERRUPT_ERROR_BIT) != 0) {
                break;
            }
        }
        if (!have_data) {
            (void)status;
            sd_wr(SD_GCTL, sd_rd(SD_GCTL) | SDXC_FIFO_RESET);
            sd_wr(SD_RISR, 0xFFFFFFFFu);
            return -1;
        }
        buf[i] = sd_rd(SD_FIFO);
    }
    if (sd_finish_data(0) != 0) {
        return -1;
    }
    if (sd_wait_card_ready() != 0) {
        return -1;
    }
    return 0;
}

static int sd_write_block(unsigned int lba, const unsigned int *buf) {
    if (g_high_capacity) {
        if (sd_start_data_cmd(24, lba, 1) != 0) {
            return -1;
        }
    } else {
        if (sd_start_data_cmd(24, lba * SD_SECTOR_SIZE, 1) != 0) {
            return -1;
        }
    }
    unsigned int words = SD_SECTOR_SIZE / 4u;
    for (unsigned int i = 0; i < words; i++) {
        int space = 0;
        unsigned int status = 0;
        for (unsigned int spin = 0; spin < SD_DATA_SPIN; spin++) {
            status = sd_rd(SD_STAR);
            if ((status & SDXC_FIFO_FULL) == 0) {
                space = 1;
                break;
            }
            if ((sd_rd(SD_RISR) & SDXC_INTERRUPT_ERROR_BIT) != 0) {
                break;
            }
        }
        if (!space) {
            (void)status;
            sd_wr(SD_GCTL, sd_rd(SD_GCTL) | SDXC_FIFO_RESET);
            sd_wr(SD_RISR, 0xFFFFFFFFu);
            return -1;
        }
        sd_wr(SD_FIFO, buf[i]);
    }
    if (sd_finish_data(1) != 0) {
        return -1;
    }
    return sd_wait_card_ready();
}

static int sd_parse_capacity(void) {
    unsigned int csd0 = g_csd[0];
    unsigned int csd1 = g_csd[1];
    unsigned int csd2 = g_csd[2];
    (void)csd0;
    if (g_high_capacity) {
        unsigned long long csize =
            ((unsigned long long)(csd1 & 0x3Fu) << 16) |
            (unsigned long long)((csd2 >> 16) & 0xFFFFu);
        g_capacity = (csize + 1ULL) * 1024ULL;
        return g_capacity ? 0 : -1;
    }
    unsigned long long csize =
        ((unsigned long long)(csd1 & 0x3FFu) << 2) |
        (unsigned long long)((csd2 >> 30) & 0x3u);
    unsigned int cmult = (csd2 >> 15) & 0x7u;
    unsigned int read_bl_len = 1u << ((csd1 >> 16) & 0xFu);
    unsigned long long bytes =
        (csize + 1ULL) * (1ULL << (cmult + 2u)) * read_bl_len;
    g_capacity = bytes / SD_SECTOR_SIZE;
    return g_capacity ? 0 : -1;
}

static int sd_wait_card_ready(void) {
    for (unsigned int retry = 0; retry < 2000u; retry++) {
        if (sd_send_cmd(13, g_rca << 16, RSP_R1) != 0) {
            return -1;
        }
        unsigned int r = g_resp[0];
        unsigned int state = (r >> 9) & 0xFu;
        if ((r & (1u << 8)) != 0 && state == 4u /* TRAN */) {
            return 0;
        }
        sd_delay_ms(1);
    }
    return -1;
}

static int sd_card_init(void) {
    g_high_capacity = 0;
    g_bus_width_4 = 0;
    g_rca = 0;
    g_capacity = 0;

    if (sd_map_ccu() != 0) {
        return -1;
    }

    sd_hw_reset();
    sd_wr(SD_TMOR, 0xFFFFFFFFu);
    sd_wr(SD_IMKR, 0);
    sd_wr(SD_BWDR, SDXC_WIDTH1);
    if (sd_set_clock(400000u) != 0) {
        return -1;
    }
    sd_delay_ms(2);

    /* CMD0: idle state. */
    if (sd_send_cmd(0, 0, RSP_NONE) != 0) {
        return -1;
    }
    sd_delay_ms(2);

    /* CMD8: SD v2 interface condition. */
    int sd_v2 = 0;
    if (sd_send_cmd(8, 0x1AAu, RSP_R7) == 0 &&
        (g_resp[0] & 0xFFu) == 0xAAu) {
        sd_v2 = 1;
    }

    /* ACMD41: wait for card initialization, query CCS/HCS. */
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

    /* CMD2: CID (long response, needed before RCA assignment). */
    if (sd_send_cmd(2, 0, RSP_R2) != 0) {
        return -1;
    }
    /* CMD3: publish RCA. */
    if (sd_send_cmd(3, 0, RSP_R6) != 0) {
        return -1;
    }
    g_rca = (g_resp[0] >> 16) & 0xFFFFu;
    if (g_rca == 0) {
        return -1;
    }
    /* CMD9: CSD (capacity). */
    if (sd_send_cmd(9, g_rca << 16, RSP_R2) != 0) {
        return -1;
    }
    g_csd[0] = g_resp[0];
    g_csd[1] = g_resp[1];
    g_csd[2] = g_resp[2];
    g_csd[3] = g_resp[3];
    if (sd_parse_capacity() != 0) {
        return -1;
    }

    /* CMD7: select card. */
    if (sd_send_cmd(7, g_rca << 16, RSP_R1B) != 0) {
        return -1;
    }
    /* CMD16: block length 512 bytes. */
    if (sd_send_cmd(16, SD_SECTOR_SIZE, RSP_R1) != 0) {
        return -1;
    }

    /* ACMD6: switch to 4-bit bus. */
    if (sd_send_cmd(55, g_rca << 16, RSP_R1) == 0 &&
        sd_send_cmd(6, 2, RSP_R1) == 0) {
        g_bus_width_4 = 1;
    }

    /* Transfer clock 24 MHz and 4-bit bus width. */
    if (sd_set_clock(24000000u) != 0) {
        return -1;
    }
    sd_wr(SD_BWDR, g_bus_width_4 ? SDXC_WIDTH4 : SDXC_WIDTH1);
    sd_barrier();
    if (sd_wait_card_ready() != 0) {
        return -1;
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
        unsigned int sector[SD_SECTOR_SIZE / sizeof(unsigned int)];
        if (sd_read_block((unsigned int)(lba + i), sector) != 0) {
            return -5;
        }
        memcpy(buf + (unsigned long)i * SD_SECTOR_SIZE, sector,
               SD_SECTOR_SIZE);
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
        if (sd_write_block((unsigned int)(lba + i), sector) != 0) {
            return -5;
        }
    }
    return 0;
}

static int sdmmc_flush_instance(int instance) {
    return instance == 0 && g_ready ? 0 : -1;
}

const oa_block_ops_t sdmmc_t113_ops = {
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
    if (sdmmc_t113_ops.init(0) != 0) {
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
    return sdmmc_t113_ops.capacity(0);
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_t113_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_t113_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (dev < 0 || dev >= SDMMC_HANDLES || !g_handle_used[dev]) {
        return -22;
    }
    return sdmmc_t113_ops.flush(0);
}
#endif
