/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "irq.h"
#include "intc.h"
#include "cap.h"

#define OA_IRQ_MAX 1024

static oa_irq_handler_t g_handlers[OA_IRQ_MAX];
static void *g_args[OA_IRQ_MAX];
static int g_owner[OA_IRQ_MAX];
static unsigned long g_events[OA_IRQ_MAX];
static int (*g_event_hook)(int pid, unsigned long bits);
static oa_irq_end_hook_t g_end_hook;
static void *g_end_hook_arg;

int irq_init(void) {
    for (int i = 0; i < OA_IRQ_MAX; i++) {
        g_handlers[i] = 0;
        g_args[i] = 0;
        g_owner[i] = 0;
        g_events[i] = 0;
    }
    g_event_hook = 0;
    g_end_hook = 0;
    g_end_hook_arg = 0;
    return intc_init();
}

int irq_set_end_hook(oa_irq_end_hook_t fn, void *arg) {
    g_end_hook = fn;
    g_end_hook_arg = arg;
    return 0;
}

void irq_dispatch_end(unsigned int irq, void *frame) {
    if (irq >= OA_IRQ_MAX) {
        return;
    }
    if (g_end_hook && frame) {
        g_end_hook(irq, frame, g_end_hook_arg);
    }
}

int irq_register(unsigned int irq, oa_irq_handler_t handler, void *arg) {
    if (irq >= OA_IRQ_MAX || !handler) {
        return -22;
    }
    g_handlers[irq] = handler;
    g_args[irq] = arg;
    return 0;
}

int irq_enable(unsigned int irq) {
    return intc_enable(irq);
}

int irq_disable(unsigned int irq) {
    return intc_disable(irq);
}

void irq_set_event_hook(int (*fn)(int pid, unsigned long bits)) {
    g_event_hook = fn;
}

#define OA_IRQ_RIGHT_ATTACH 1U

int irq_cap_grant(int pid, unsigned int irq) {
    if (pid <= 0 || irq >= OA_IRQ_MAX) {
        return -22;
    }
    int token = cap_grant_base(pid, OA_CAP_OBJ_IRQ, irq,
                                OA_IRQ_RIGHT_ATTACH);
    return token < 0 ? token : 0;
}

int irq_cap_revoke(int pid, unsigned int irq) {
    if (pid <= 0 || irq >= OA_IRQ_MAX) {
        return -22;
    }
    return cap_revoke(pid, OA_CAP_OBJ_IRQ, irq);
}

int irq_attach(int pid, unsigned int irq, unsigned long event_bit) {
    if (pid <= 0 || irq >= OA_IRQ_MAX || event_bit == 0) {
        return -22;
    }
    unsigned int rights = 0;
    if (cap_lookup_root(pid, OA_CAP_OBJ_IRQ, irq, &rights) != 0 ||
        (rights & OA_IRQ_RIGHT_ATTACH) == 0) {
        return -1;
    }
    if (g_handlers[irq] || (g_owner[irq] != 0 && g_owner[irq] != pid)) {
        return -16;
    }
    g_owner[irq] = pid;
    g_events[irq] = event_bit;
    return irq_enable(irq);
}

int irq_detach(int pid, unsigned int irq) {
    if (pid <= 0 || irq >= OA_IRQ_MAX) {
        return -22;
    }
    if (g_owner[irq] != pid) {
        return -1;
    }
    g_owner[irq] = 0;
    g_events[irq] = 0;
    (void)irq_disable(irq);
    return 0;
}

int irq_rearm(int pid, unsigned long event_mask) {
    int armed = 0;
    if (pid <= 0 || event_mask == 0) {
        return -22;
    }
    for (int irq = 0; irq < OA_IRQ_MAX; irq++) {
        if (g_owner[irq] == pid && (g_events[irq] & event_mask) != 0) {
            if (irq_enable((unsigned int)irq) == 0) {
                armed = 1;
            }
        }
    }
    return armed;
}

void irq_release(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int irq = 0; irq < OA_IRQ_MAX; irq++) {
        if (g_owner[irq] == pid) {
            g_owner[irq] = 0;
            g_events[irq] = 0;
            (void)irq_disable((unsigned int)irq);
        }
    }
}

void irq_dispatch(unsigned int irq) {
    if (irq >= OA_IRQ_MAX) {
        return;
    }
    if (g_handlers[irq]) {
        g_handlers[irq](irq, g_args[irq]);
        return;
    }
    if (g_owner[irq] > 0) {
        int owner = g_owner[irq];
        unsigned long bits = g_events[irq];
        (void)irq_disable(irq);
        if (g_event_hook) {
            (void)g_event_hook(owner, bits);
        }
    }
}

void irq_eoi(unsigned int irq) {
    intc_eoi(irq);
}
