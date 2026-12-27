/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * SMCCC conduit wrappers for PSCI.  AAPCS64 already passes the first eight
 * arguments in x0..x7, so a plain call lands every argument in the right
 * register and the caller treats x0..x18 as clobbered for the next call.
 */

    .text

    .global oa_smccc_smc
    .type oa_smccc_smc, %function
oa_smccc_smc:
    smc #0
    ret
    .size oa_smccc_smc, . - oa_smccc_smc

    .global oa_smccc_hvc
    .type oa_smccc_hvc, %function
oa_smccc_hvc:
    hvc #0
    ret
    .size oa_smccc_hvc, . - oa_smccc_hvc
