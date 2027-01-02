/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 *
 * Independent AArch64 EL2 hypervisor: boot at EL2, isolate the monitor with
 * stage-2, emulate minimal PSCI, and enter a Linux arm64 Image at EL1.
 */

#include "hyp.h"

static inline u64 hyp_read_current_el(void) {
    u64 v;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(v));
    return (v >> 2) & 0x3UL;
}

static inline u32 hyp_rd32(u64 addr) {
    return *(volatile u32 *)(unsigned long)addr;
}

static u64 hyp_linux_entry(u64 base) {
    /*
     * Linux arm64 Image (including EFI-stub builds that start with "MZ")
     * is entered at its load address: code0/code1 at offset 0 branch to
     * stext. QEMU direct boot does the same.
     */
    if ((hyp_rd32(base) & 0xFFFFU) == 0x5A4DU ||
        hyp_rd32(base + 0x38UL) == 0x644D5241U) {
        return base;
    }
    return 0;
}

static void *hyp_el2_dispatch(struct exception_el2_frame *frame,
                              unsigned int kind) {
    unsigned long esr;
    u32 ec;

    if (kind == EXCEPTION_EL2_KIND_SYNC) {
        esr = exception_el2_esr();
        ec = (u32)((esr >> 26) & 0x3FUL);

        if (ec == 0x16U || ec == 0x17U) { /* HVC / SMC */
            frame->x[0] = hyp_psci_handle(
                frame->x[0], frame->x[1], frame->x[2], frame->x[3]);
            return frame;
        }

        if (ec == 0x24U || ec == 0x20U) { /* Data/Instruction abort from lower EL */
            console_puts("\n[hyp] guest abort ec=");
            console_puthex(ec);
            console_puts(" esr=");
            console_puthex(esr);
            console_puts(" far=");
            console_puthex(exception_el2_far());
            console_puts(" hpfar=");
            console_puthex(exception_el2_hpfar());
            console_puts(" elr=");
            console_puthex(frame->elr);
            console_putc('\n');
            hyp_halt();
            return frame;
        }

        if (ec == 0x01U) { /* Trapped WFI/WFE: skip instruction */
            frame->elr += 4;
            return frame;
        }

        console_puts("\n[hyp] unhandled lower sync ec=");
        console_puthex(ec);
        console_puts(" esr=");
        console_puthex(esr);
        console_puts(" elr=");
        console_puthex(frame->elr);
        console_putc('\n');
        hyp_halt();
        return frame;
    }

    console_puts("\n[hyp] unexpected EL2 exception kind=");
    console_puthex((u64)kind);
    console_puts(" esr=");
    console_puthex(exception_el2_esr());
    console_puts(" elr=");
    console_puthex(frame ? frame->elr : 0UL);
    console_puts(" far=");
    console_puthex(exception_el2_far());
    console_putc('\n');
    hyp_halt();
    return frame;
}

void hypervisor_main(const oa_hyp_boot_info_t *info) {
    u64 el = hyp_read_current_el();
    u64 entry;
    void *dtb;

    console_init_with_base(info->uart_base, (unsigned int)info->uart_clock);
    console_puts("\n[hyp] EL2 boot\n");
    console_puts("[hyp] current_el=");
    console_putdec(el);
    console_putc('\n');

    if (el != 2UL) {
        console_puts("[hyp] fatal: not running at EL2\n");
        hyp_halt();
    }

    exception_el2_init();
    exception_el2_set_dispatch(hyp_el2_dispatch);

    dtb = (void *)info->dtb_addr;
    console_puts("[hyp] dtb=");
    console_puthex((u64)(unsigned long)dtb);
    console_putc('\n');

    if (hyp_fdt_patch(dtb, info->linux_mem_base, info->linux_mem_size) != 0) {
        console_puts("[hyp] fatal: FDT patch failed\n");
        hyp_halt();
    }
    console_puts("[hyp] fdt memory patched\n");
    hyp_fdt_log_chosen(dtb);

    hyp_stage2_init(info);
    hyp_stage2_enable();
    console_puts("[hyp] stage2 ready\n");

    /* Allow EL1 to use the physical counter/timer and FP/SIMD. */
    __asm__ volatile(
        "mov x0, #3\n"
        "msr cnthctl_el2, x0\n"
        "msr cntvoff_el2, xzr\n"
        "mrs x0, cptr_el2\n"
        "bic x0, x0, #(1 << 10)\n"
        "msr cptr_el2, x0\n"
        "mov x0, #0xf\n"
        "msr icc_sre_el2, x0\n"
        "isb\n"
        :
        :
        : "x0", "memory");

    /* Reset guest EL1 control state. */
    __asm__ volatile(
        "ldr x0, =0x30C50830\n"
        "msr sctlr_el1, x0\n"
        "mov x0, #(3 << 20)\n"
        "msr cpacr_el1, x0\n"
        "msr ttbr0_el1, xzr\n"
        "msr ttbr1_el1, xzr\n"
        "msr tcr_el1, xzr\n"
        "msr mair_el1, xzr\n"
        "isb\n"
        :
        :
        : "x0", "memory");

    entry = hyp_linux_entry(info->linux_load_addr);
    if (!entry) {
        console_puts("[hyp] fatal: no valid Linux Image at ");
        console_puthex(info->linux_load_addr);
        console_putc('\n');
        hyp_halt();
    }
    console_puts("[hyp] linux entry=");
    console_puthex(entry);
    console_putc('\n');
    console_puts("[hyp] jumping to linux\n");

    exception_el2_enter(entry, 0x3c5UL, (u64)(unsigned long)dtb);
}

void hyp_halt(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

void hyp_qemu_exit(void) {
    register u64 x0 __asm__("x0") = 0x18;    /* SYS_EXIT */
    register u64 x1 __asm__("x1") = 0x20026; /* ADP_Stopped_ApplicationExit */
    __asm__ volatile("hlt #0xf000" : "+r"(x0) : "r"(x1) : "memory");
    hyp_halt();
}
