/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * Architecture-neutral hypervisor core: boot orchestration, guest entry
 * and guest exit policy. Architecture-specific virtualization setup lives
 * in the arch backend selected by hyp_arch_ops().
 */

#include "hyp.h"

void hyp_handle_exit(hyp_exit_t *exit) {
    const hyp_arch_ops_t *arch = hyp_arch_ops();

    if (exit->kind == HYP_EXIT_HYPERCALL) {
        exit->ret = arch->hypercall(exit->args[0], exit->args[1],
                                    exit->args[2], exit->args[3]);
        return;
    }

    if (exit->kind == HYP_EXIT_WFI) {
        exit->advance_pc = 1;
        return;
    }

    if (exit->kind == HYP_EXIT_MMIO) {
        serial_puts("\n[hyp] guest abort esr=");
        hyp_puthex(exit->esr);
        serial_puts(" far=");
        hyp_puthex(exit->far);
        serial_puts(" hpfar=");
        hyp_puthex(exit->hpfar);
        serial_puts(" elr=");
        hyp_puthex(exit->elr);
        serial_putc('\n');
        arch->halt();
        return;
    }

    serial_puts("\n[hyp] unhandled guest exit kind=");
    hyp_puthex((u64)exit->kind);
    serial_puts(" esr=");
    hyp_puthex(exit->esr);
    serial_puts(" elr=");
    hyp_puthex(exit->elr);
    serial_puts(" far=");
    hyp_puthex(exit->far);
    serial_putc('\n');
    arch->halt();
}

void hypervisor_main(const oa_hyp_boot_info_t *info) {
    const hyp_arch_ops_t *arch = hyp_arch_ops();
    hyp_guest_entry_t guest;

    if (!arch || !arch->init || !arch->prepare_guest ||
        !arch->enter_guest || !arch->hypercall || !arch->halt) {
        serial_puts("[hyp] fatal: missing arch backend\n");
        if (arch && arch->halt) {
            arch->halt();
        }
        return;
    }

    serial_puts("[hyp] arch=");
    serial_puts(arch->name);
    serial_putc('\n');

    if (arch->init(info) != 0) {
        serial_puts("[hyp] fatal: arch init failed\n");
        arch->halt();
        return;
    }
    serial_puts("[hyp] stage2 ready\n");

    if (arch->prepare_guest(info, &guest) != 0) {
        serial_puts("[hyp] fatal: no valid guest image\n");
        arch->halt();
        return;
    }

    serial_puts("[hyp] linux entry=");
    hyp_puthex(guest.entry);
    serial_putc('\n');
    serial_puts("[hyp] jumping to linux\n");

    arch->enter_guest(&guest);
    arch->halt();
}
