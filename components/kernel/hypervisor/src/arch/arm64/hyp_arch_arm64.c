/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * AArch64 EL2 backend for the architecture-neutral hypervisor core.
 */

#include "hyp.h"
#include "exception_el2.h"
#include "psci.h"
#include "mmu_el2.h"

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
    hyp_exit_t exit;
    unsigned long esr = exception_el2_esr();
    u32 ec = (u32)((esr >> 26) & 0x3FUL);

    exit.esr = esr;
    exit.far = exception_el2_far();
    exit.hpfar = exception_el2_hpfar();
    exit.elr = frame ? frame->elr : 0UL;
    exit.ret = 0;
    exit.advance_pc = 0;
    exit.args[0] = frame ? frame->x[0] : 0UL;
    exit.args[1] = frame ? frame->x[1] : 0UL;
    exit.args[2] = frame ? frame->x[2] : 0UL;
    exit.args[3] = frame ? frame->x[3] : 0UL;

    if (kind == EXCEPTION_EL2_KIND_SYNC) {
        if (ec == 0x16U || ec == 0x17U) { /* HVC / SMC */
            exit.kind = HYP_EXIT_HYPERCALL;
            hyp_handle_exit(&exit);
            frame->x[0] = exit.ret;
            return frame;
        }
        if (ec == 0x24U || ec == 0x20U) { /* Data/Instruction abort */
            exit.kind = HYP_EXIT_MMIO;
            hyp_handle_exit(&exit);
            return frame;
        }
        if (ec == 0x01U) { /* Trapped WFI/WFE: skip instruction */
            exit.kind = HYP_EXIT_WFI;
            hyp_handle_exit(&exit);
            if (exit.advance_pc) {
                frame->elr += 4;
            }
            return frame;
        }
        exit.kind = HYP_EXIT_FATAL;
        hyp_handle_exit(&exit);
        return frame;
    }

    if (kind == EXCEPTION_EL2_KIND_IRQ) {
        exit.kind = HYP_EXIT_IRQ;
    } else if (kind == EXCEPTION_EL2_KIND_FIQ) {
        exit.kind = HYP_EXIT_FIQ;
    } else {
        exit.kind = HYP_EXIT_FATAL;
    }
    hyp_handle_exit(&exit);
    return frame;
}

static void hyp_arch_halt(void) {
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void hyp_arch_qemu_exit(void) {
    register u64 x0 __asm__("x0") = 0x18;    /* SYS_EXIT */
    register u64 x1 __asm__("x1") = 0x20026; /* ADP_Stopped_ApplicationExit */
    __asm__ volatile("hlt #0xf000" : "+r"(x0) : "r"(x1) : "memory");
}

static void hyp_arch_power_off(void) {
    hyp_arch_qemu_exit();
    hyp_arch_halt();
}

static void hyp_arch_reset(void) {
    hyp_arch_qemu_exit();
    hyp_arch_halt();
}

static void hyp_arch_psci_power(unsigned int action) {
    if (action == PSCI_ACTION_SYSTEM_OFF) {
        hyp_arch_power_off();
        return;
    }
    if (action == PSCI_ACTION_SYSTEM_RESET) {
        hyp_arch_reset();
        return;
    }
    hyp_arch_halt();
}

static int hyp_arch_init(const oa_hyp_boot_info_t *info) {
    u64 el = hyp_read_current_el();

    serial_puts("[hyp] current_el=");
    hyp_putdec(el);
    serial_putc('\n');

    if (el != 2UL) {
        serial_puts("[hyp] fatal: not running at EL2\n");
        return -1;
    }

    exception_el2_init();
    exception_el2_set_dispatch(hyp_el2_dispatch);
    psci_init(hyp_arch_psci_power);

    /* HCR_EL2: RW=1 (EL1 AArch64), TSC=1 (trap SMC); VM is set by mmu.el2. */
    __asm__ volatile(
        "mov x0, %0\n"
        "msr hcr_el2, x0\n"
        "isb\n"
        :
        : "r"((1UL << 31) | (1UL << 19))
        : "x0", "memory");

    mmu_el2_init(info->ram_base, info->linux_mem_base, info->linux_mem_size);
    mmu_el2_enable();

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

    return 0;
}

static int hyp_arch_prepare_guest(const oa_hyp_boot_info_t *info,
                                  hyp_guest_entry_t *entry) {
    u64 kernel_entry = hyp_linux_entry(info->linux_load_addr);

    if (!kernel_entry) {
        serial_puts("[hyp] fatal: no valid Linux Image at ");
        hyp_puthex(info->linux_load_addr);
        serial_putc('\n');
        return -1;
    }
    entry->entry = kernel_entry;
    entry->dtb = info->dtb_addr;
    return 0;
}

static void hyp_arch_enter_guest(const hyp_guest_entry_t *entry) {
    exception_el2_enter(entry->entry, 0x3c5UL, (u64)entry->dtb);
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static unsigned long hyp_arch_hypercall(unsigned long fn, unsigned long a1,
                                        unsigned long a2, unsigned long a3) {
    return psci_handle(fn, a1, a2, a3);
}

static const hyp_arch_ops_t g_arm64_arch_ops = {
    .name = "arm64",
    .init = hyp_arch_init,
    .prepare_guest = hyp_arch_prepare_guest,
    .enter_guest = hyp_arch_enter_guest,
    .hypercall = hyp_arch_hypercall,
    .halt = hyp_arch_halt,
    .power_off = hyp_arch_power_off,
    .reset = hyp_arch_reset,
};

const hyp_arch_ops_t *hyp_arch_ops(void) {
    return &g_arm64_arch_ops;
}
