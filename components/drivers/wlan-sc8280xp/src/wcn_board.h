/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef Q8B_WCN_BOARD_H
#define Q8B_WCN_BOARD_H
#include <stdint.h>
#include "pcie_sc8280xp.h"

/* Firmware policy of the board this driver was built for. The Q8B rule
 * selects the QCNFA765 image from the PCI subsystem IDs. Gaokun3's soldered
 * Huawei module reports the same 17cb:0108 identity, so there the common
 * WCN6855 image is always used; Linux ath11k also picks nfa765 by machine. */
#define WCN_BOARD_QCNFA765_BY_SUBSYSTEM 0

/* True when the card with this packed subsystem identity (device << 16 |
 * vendor) uses the QCNFA765 firmware directory. */
int wcn_board_qcnfa765(uint32_t subsystem);

/* Returned buffers belong to the caller and must be freed. */
uint8_t *wcn_read_file(const char *path, unsigned limit, unsigned *size);
void wcn_board_set_subsystem(uint16_t vendor, uint16_t device);
int wcn_board_set_config_variant(const char *variant);
uint8_t *wcn_board_data(unsigned chip, unsigned board, int regdb, unsigned *size);
/* 64-bit SoC identity (QFPROM serial/OEM id), 0 when unavailable. */
uint64_t wcn_board_cpu_id(void);
#endif
