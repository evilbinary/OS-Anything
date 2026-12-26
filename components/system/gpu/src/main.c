/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * EL0 gpu service.  It links the gpu.v1 user driver (gpu-sc8280xp)
 * directly, brings up the GPU power domains, probes RBBM_IDENT and answers
 * IPC requests for open/close/info.  The direct driver grantees the GPU
 * MMIO window and device capability through the assembly binding plan.
 */

#include "gpu.h"
#include "gpu_ipc.h"
#include "libuser.h"
#include "mk.h"
#include "gpu_ipc_wire.generated.h"

static void gpu_print_info(const gpu_info_t *info) {
    char buf[200];
    oa_snprintf(buf, sizeof(buf),
                "[gpu] sc8280xp chip=0x%08x power=0x%03x gmu_rcg=0x%08x "
                "hub_rcg=0x%08x cx_gdsc=0x%08x/0x%08x\n",
                info->chip_id, info->power_state, info->gmu_rcg_cfg,
                info->hub_rcg_cfg, info->cx_gdsc, info->cx_gdsc_hw);
    mk_console_puts(buf);
}

static void op_open(mk_msg_t *msg) {
    char name[GPU_IPC_NAME_MAX];
    if (gpu_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = GPU_IPC_INVALID;
        return;
    }
    int dev = gpu_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(mk_msg_t *msg) {
    int rc = gpu_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_info(mk_msg_t *msg) {
    gpu_info_t cur;
    int rc = gpu_info((int)msg->words[0], &cur);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = cur.chip_id;
    msg->words[1] = cur.power_state;
    msg->words[2] = cur.gmu_rcg_cfg;
    msg->words[3] = cur.hub_rcg_cfg;
    msg->words[4] = cur.cx_gdsc;
    msg->words[5] = cur.cx_gdsc_hw;
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(mk_msg_t *msg);
} gpu_ipc_op_t;

#include "gpu_ipc_dispatch.generated.h"

static void handle_request(mk_msg_t *msg) {
    msg->code = 0;
    for (unsigned int i = 0; i < GPU_IPC_DISPATCH_COUNT; i++) {
        if (g_gpu_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_gpu_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = GPU_IPC_INVALID;
}

int main(void) {
    int dev = gpu_open(0);
    if (dev < 0) {
        mk_console_puts("[gpu] open failed\n");
        mk_exit(1);
        return 1;
    }
    gpu_info_t info;
    if (gpu_info(dev, &info) == 0) {
        gpu_print_info(&info);
    } else {
        mk_console_puts("[gpu] info failed\n");
    }
    if (mk_service_register("gpu", 1, MK_EP_GPU) != 0) {
        mk_console_puts("[gpu] service register failed\n");
    }
    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_GPU, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
