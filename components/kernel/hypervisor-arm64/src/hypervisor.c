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

extern char el2_vectors[];

static inline u64 hyp_read_esr_el2(void) {
    u64 v;
    __asm__ volatile("mrs %0, esr_el2" : "=r"(v));
    return v;
}

static inline u64 hyp_read_elr_el2(void) {
    u64 v;
    __asm__ volatile("mrs %0, elr_el2" : "=r"(v));
    return v;
}

static inline u64 hyp_read_far_el2(void) {
    u64 v;
    __asm__ volatile("mrs %0, far_el2" : "=r"(v));
    return v;
}

static inline u64 hyp_read_hpfar_el2(void) {
    u64 v;
    __asm__ volatile("mrs %0, hpfar_el2" : "=r"(v));
    return v;
}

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

void hypervisor_main(const oa_hyp_boot_info_t *info) {
    u64 el = hyp_read_current_el();
    u64 entry;
    void *dtb;

    hyp_console_init(info->uart_base, info->uart_clock);
    hyp_puts("\n[hyp] EL2 boot\n");
    hyp_puts("[hyp] current_el=");
    hyp_putdec(el);
    hyp_putc('\n');

    if (el != 2UL) {
        hyp_puts("[hyp] fatal: not running at EL2\n");
        hyp_halt();
    }

    hyp_vectors_install();

    dtb = (void *)info->dtb_addr;
    hyp_puts("[hyp] dtb=");
    hyp_puthex((u64)(unsigned long)dtb);
    hyp_putc('\n');

    if (hyp_fdt_patch(dtb, info->linux_mem_base, info->linux_mem_size) != 0) {
        hyp_puts("[hyp] fatal: FDT patch failed\n");
        hyp_halt();
    }
    hyp_puts("[hyp] fdt memory patched\n");
    hyp_fdt_log_chosen(dtb);

    hyp_stage2_init(info);
    hyp_stage2_enable();
    hyp_puts("[hyp] stage2 ready\n");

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
        hyp_puts("[hyp] fatal: no valid Linux Image at ");
        hyp_puthex(info->linux_load_addr);
        hyp_putc('\n');
        hyp_halt();
    }
    hyp_puts("[hyp] linux entry=");
    hyp_puthex(entry);
    hyp_putc('\n');
    hyp_puts("[hyp] jumping to linux\n");

    hyp_enter_el1(entry, (u64)(unsigned long)dtb);
}

void hyp_vectors_install(void) {
    u64 vbar = (u64)(unsigned long)el2_vectors;
    __asm__ volatile("msr vbar_el2, %0\nisb\n" : : "r"(vbar) : "memory");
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

void el2_sync_handler(hyp_trap_frame_t *frame) {
    u64 esr = hyp_read_esr_el2();
    u32 ec = (u32)((esr >> 26) & 0x3FUL);

    if (ec == 0x16U || ec == 0x17U) { /* HVC / SMC */
        frame->x[0] = hyp_psci_handle(
            frame->x[0], frame->x[1], frame->x[2], frame->x[3]);
        return;
    }

    if (ec == 0x24U || ec == 0x20U) { /* Data/Instruction abort from lower EL */
        hyp_puts("\n[hyp] guest abort ec=");
        hyp_puthex(ec);
        hyp_puts(" esr=");
        hyp_puthex(esr);
        hyp_puts(" far=");
        hyp_puthex(hyp_read_far_el2());
        hyp_puts(" hpfar=");
        hyp_puthex(hyp_read_hpfar_el2());
        hyp_puts(" elr=");
        hyp_puthex(hyp_read_elr_el2());
        hyp_putc('\n');
        hyp_halt();
    }

    if (ec == 0x01U) { /* Trapped WFI/WFE: skip instruction */
        frame->elr += 4;
        return;
    }

    hyp_puts("\n[hyp] unhandled lower sync ec=");
    hyp_puthex(ec);
    hyp_puts(" esr=");
    hyp_puthex(esr);
    hyp_puts(" elr=");
    hyp_puthex(hyp_read_elr_el2());
    hyp_putc('\n');
    hyp_halt();
}

void el2_unexpected_handler(hyp_trap_frame_t *frame) {
    (void)frame;
    hyp_puts("\n[hyp] unexpected EL2 exception esr=");
    hyp_puthex(hyp_read_esr_el2());
    hyp_puts(" elr=");
    hyp_puthex(hyp_read_elr_el2());
    hyp_puts(" far=");
    hyp_puthex(hyp_read_far_el2());
    hyp_putc('\n');
    hyp_halt();
}
