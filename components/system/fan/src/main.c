/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * EL0 fan service and thermal control policy.
 *
 * It links fan.v1 user driver (fan-bcm2712) and uses gpio.v1 (through the
 * gpio IPC service) for the GPIO45 PWM1 pin setup.  The control table and
 * hysteresis match YiYiYa app/cmd/fand.c:
 *   >= 75C -> 10, >= 65C -> 8, >= 55C -> 6, >= 45C -> 4, below -> 2
 * Up-steps take effect immediately; down-steps require the temperature to
 * fall 3C below the current level's threshold.
 *
 * The loop wakes in short syscall-sleep slices so IPC requests stay
 * responsive without blocking the clock service.
 */

#include "fan.h"
#include "fan_ipc.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "fan_ipc_wire.generated.h"

#define FAN_TEMP_STEPS 4
#define FAN_LEVEL_MIN 2U
#define FAN_HYST_MC 3000
#define FAN_CTRL_TICKS 2000UL
#define FAN_SLEEP_SLICE_TICKS 20UL

static const int g_up_mc[FAN_TEMP_STEPS] = {75000, 65000, 55000, 45000};
static const unsigned int g_level_of[FAN_TEMP_STEPS] = {10U, 8U, 6U, 4U};

static int g_fan_dev = -1;
static int g_last_temp;
static int g_temp_ok;
static int g_temp_fail_logged;
static unsigned int g_last_level = FAN_LEVEL_DEFAULT;

static unsigned int fan_level_for(int mc, unsigned int cur) {
    unsigned int target = FAN_LEVEL_MIN;
    for (int i = 0; i < FAN_TEMP_STEPS; i++) {
        if (mc >= g_up_mc[i]) {
            target = g_level_of[i];
            break;
        }
    }
    if (target >= cur) {
        return target;
    }
    for (int i = 0; i < FAN_TEMP_STEPS; i++) {
        if (g_level_of[i] == cur) {
            return mc <= g_up_mc[i] - FAN_HYST_MC ? target : cur;
        }
    }
    return target;
}

static void fan_log_state(int force) {
    char buf[96];
    if (g_temp_ok) {
        int mc = g_last_temp;
        int whole = mc / 1000;
        int frac = (mc < 0 ? -mc : mc) / 100 % 10;
        oa_snprintf(buf, sizeof(buf), "[fan] level %u/10 temp %d.%d c\n",
                    g_last_level, whole, frac);
    } else if (!g_temp_fail_logged || force) {
        oa_snprintf(buf, sizeof(buf),
                    "[fan] level %u/10 temp unavailable\n",
                    g_last_level);
    } else {
        return;
    }
    rt_console_puts(buf);
}

static void fan_control_step(int log_always) {
    int mc = 0;
    unsigned int cur = 0;
    if (fan_get_level(g_fan_dev, &cur) != 0) {
        cur = g_last_level;
    }
    int changed = 0;
    if (fan_get_temp(g_fan_dev, &mc) == 0) {
        g_last_temp = mc;
        g_temp_ok = 1;
        g_temp_fail_logged = 0;
        unsigned int target = fan_level_for(mc, cur);
        if (target != cur) {
            if (fan_set_level(g_fan_dev, target) == 0) {
                cur = target;
                changed = 1;
            }
        }
    } else {
        g_temp_ok = 0;
        if (!g_temp_fail_logged) {
            g_temp_fail_logged = 1;
            changed = 1;
        }
    }
    g_last_level = cur;
    if (changed || log_always) {
        fan_log_state(log_always);
    }
}

static void op_open(oa_ipc_msg_t *msg) {
    char name[FAN_IPC_NAME_MAX];
    if (fan_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = FAN_IPC_INVALID;
        return;
    }
    int dev = fan_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(oa_ipc_msg_t *msg) {
    int rc = fan_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_set_level(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    unsigned int level = (unsigned int)msg->words[1];
    int rc = fan_set_level(dev, level);
    if (rc == 0) {
        g_last_level = level;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_get_level(oa_ipc_msg_t *msg) {
    unsigned int level = 0;
    int rc = fan_get_level((int)msg->words[0], &level);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)level;
    msg->code = 0;
}

static void op_get_temp(oa_ipc_msg_t *msg) {
    int mc = 0;
    int rc = fan_get_temp((int)msg->words[0], &mc);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)(long)mc;
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} fan_ipc_op_t;

#include "fan_ipc_dispatch.generated.h"

static void handle_request(oa_ipc_msg_t *msg) {
    msg->code = 0;
    for (unsigned int i = 0; i < FAN_IPC_DISPATCH_COUNT; i++) {
        if (g_fan_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_fan_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = FAN_IPC_INVALID;
}

int main(void) {
    g_fan_dev = fan_open(0);
    if (g_fan_dev < 0) {
        rt_console_puts("[fan] open failed\n");
        rt_exit(1);
        return 1;
    }
    fan_control_step(1);
    if (oa_service_register("fan", 1, OA_EP_FAN) != 0) {
        rt_console_puts("[fan] service register failed\n");
    }
    unsigned long elapsed = 0;
    for (;;) {
        oa_ipc_msg_t msg;
        while (rt_ipc_try_recv(OA_EP_FAN, &msg) == 0) {
            handle_request(&msg);
            msg.label = OA_IPC_OP_REPLY;
            rt_ipc_reply(&msg);
        }
        if (rt_sleep_ticks(FAN_SLEEP_SLICE_TICKS) < 0) {
            rt_yield();
        }
        elapsed += FAN_SLEEP_SLICE_TICKS;
        if (elapsed >= FAN_CTRL_TICKS) {
            elapsed = 0;
            fan_control_step(0);
        }
    }
    rt_exit(0);
    return 0;
}
