/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 */

#ifndef OA_EXCEPTION_EL2_H
#define OA_EXCEPTION_EL2_H

#define OA_EXCEPTION_EL2_FRAME_SIZE 272UL

#define EXCEPTION_EL2_KIND_SYNC 0U
#define EXCEPTION_EL2_KIND_IRQ 1U
#define EXCEPTION_EL2_KIND_FIQ 2U
#define EXCEPTION_EL2_KIND_SERROR 3U
#define EXCEPTION_EL2_KIND_CURRENT_SYNC 4U
#define EXCEPTION_EL2_KIND_CURRENT_IRQ 5U
#define EXCEPTION_EL2_KIND_CURRENT_FIQ 6U
#define EXCEPTION_EL2_KIND_CURRENT_SERROR 7U
#define EXCEPTION_EL2_KIND_FATAL 8U

struct exception_el2_frame {
    unsigned long x[31];
    unsigned long elr;
    unsigned long spsr;
    unsigned long sp_el1;
};

typedef struct exception_el2_frame exception_el2_frame_t;

typedef void *(*exception_el2_dispatch_t)(struct exception_el2_frame *frame,
                                          unsigned int kind);

int exception_el2_init(void);
int exception_el2_set_dispatch(exception_el2_dispatch_t fn);
unsigned long exception_el2_esr(void);
unsigned long exception_el2_far(void);
unsigned long exception_el2_hpfar(void);
void exception_el2_enter(unsigned long entry, unsigned long spsr,
                         unsigned long arg);

#endif
