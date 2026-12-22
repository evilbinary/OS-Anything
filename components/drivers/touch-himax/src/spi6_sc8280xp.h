/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP QUPv3 SPI6 (GENI serial engine 6 @ 0x00998000) FIFO-polled host.
 */

#ifndef OA_SPI6_SC8280XP_H
#define OA_SPI6_SC8280XP_H

int spi6_sc8280xp_init(void);

/* Full-duplex transfer: tx may be NULL (send zero), rx may be NULL. */
int spi6_sc8280xp_xfer(const unsigned char *tx, unsigned char *rx,
                       unsigned int len);

/* Single-CS command/read stream used by Himax raw frame reads. */
int spi6_sc8280xp_xfer_stream(const unsigned char *cmd, unsigned int cmd_len,
                              unsigned char *rx, unsigned int rx_len);

#endif /* OA_SPI6_SC8280XP_H */
