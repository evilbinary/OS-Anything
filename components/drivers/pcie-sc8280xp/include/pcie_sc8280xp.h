/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP / gaokun3 PCIe4 host bring-up for the soldered WCN6855 WLAN
 * endpoint.  Ported from the Q8B q8b-pcie user-space host driver to the
 * OS-Anything EL0 syscall/DMA model.
 */

#ifndef OA_PCIE_SC8280XP_H
#define OA_PCIE_SC8280XP_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t controller;
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint8_t header_type;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subsystem_vendor;
    uint16_t subsystem_device;
    uint32_t class_code;
    uint8_t revision;
    uint16_t command;
    uint64_t bar[6];
    uint64_t bar_phys[6];
    uint32_t bar_size[6];
    uint8_t pcie_cap;
    uint8_t link_speed;
    uint8_t link_width;
    uint8_t vpd_cap;
    uint8_t vpd_mac_valid;
    uint8_t vpd_mac[6];
    uint8_t serial_valid;
    uint8_t _serial_pad[7];
    uint64_t serial_number;
} sc8280xp_pcie_device_t;

#define SC8280XP_PCIE_WLAN_VENDOR_ID 0x17cbu
#define SC8280XP_PCIE_WLAN_DEVICE_ID 0x1103u
#define SC8280XP_PCIE_ENABLE_MEMORY  0x0002u
#define SC8280XP_PCIE_ENABLE_MASTER  0x0004u
#define SC8280XP_PCIE_DISABLE_ASPM   0x0008u
#define SC8280XP_PCIE_ASSIGN_RESOURCES 0x0010u

/* Bring up PCIe4 once and return the immutable WCN6855 endpoint snapshot.
 * Returns 0 when the link is up and the endpoint was enumerated. */
int sc8280xp_pcie_wlan_probe(sc8280xp_pcie_device_t *out);

/* Bring up PCIe2A once and return the immutable NVMe endpoint snapshot.
 * Prefers a firmware-trained link and falls back to the SC8280XP cold
 * clock/PHY/reset sequence. Returns 0 on success. */
int sc8280xp_pcie_nvme_probe(sc8280xp_pcie_device_t *out);

/* Map one assigned BAR into the calling process. */
int sc8280xp_pcie_map_bar(const sc8280xp_pcie_device_t *device, unsigned bar,
                          uint32_t size, uintptr_t *out_va);

/* Restore PCI memory/bus-master decode and the endpoint MSI target after a
 * WCN6855 SOC reset (which clears function configuration). */
int sc8280xp_pcie_prepare_wlan_dma(void);

/* Internal WCN helper: request the one-time PCIe4 bringup. */
int sc8280xp_pcie_power_on(unsigned max_generation);
int sc8280xp_pcie_probe_wlan(sc8280xp_pcie_device_t *out);

#endif /* OA_PCIE_SC8280XP_H */
