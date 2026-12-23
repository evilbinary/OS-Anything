/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-23
 *
 * pcie.v1 function-call interface for the SC8280XP PCIe4 root complex.
 */

#ifndef OA_PCIE_H
#define OA_PCIE_H

int pcie_init_with_base(unsigned long base);
int pcie_init(void);
int pcie_link_up(void);
unsigned int pcie_status(void);
unsigned int pcie_config_read32(unsigned int bus, unsigned int devfn,
                                unsigned int where);
int pcie_config_write32(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned int value);
unsigned int pcie_config_read16(unsigned int bus, unsigned int devfn,
                                unsigned int where);
int pcie_config_write16(unsigned int bus, unsigned int devfn,
                        unsigned int where, unsigned short value);
unsigned int pcie_config_read8(unsigned int bus, unsigned int devfn,
                               unsigned int where);
int pcie_config_write8(unsigned int bus, unsigned int devfn,
                       unsigned int where, unsigned char value);
int pcie_find_capability(unsigned int bus, unsigned int devfn,
                         unsigned int cap_id);
int pcie_bar_assign(unsigned int bus, unsigned int devfn,
                    unsigned int bar, unsigned long long addr);
int pcie_set_inbound_window(unsigned int win, unsigned long long pci_base,
                            unsigned long long cpu_base,
                            unsigned long long size);
int pcie_enable_bus(unsigned int secondary_bus);
int pcie_set_outbound_window(unsigned int win, unsigned long cpu_base,
                             unsigned long pci_base, unsigned long size);

#endif /* OA_PCIE_H */
