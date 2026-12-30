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
#include "gpu_low.h"
#include "gpu_ipc.h"
#include "gpu_low_ipc.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"
#include "gpu_ipc_wire.generated.h"

#define GPU_SVC_DEV_MAX 32
#define GPU_SVC_JOB_MAX 32

typedef struct {
    unsigned char used;
    int pid;
} gpu_svc_dev_t;

typedef struct {
    unsigned char used;
    int pid;
    int dev;
} gpu_svc_res_t;

static gpu_svc_dev_t g_svc_devs[GPU_SVC_DEV_MAX];
static gpu_svc_res_t g_svc_bos[GPU_LOW_MAX_BO];
static gpu_svc_res_t g_svc_fences[GPU_LOW_MAX_FENCE];
static gpu_svc_res_t g_svc_jobs[GPU_SVC_JOB_MAX];
static unsigned int g_svc_reap_tick;

static void gpu_svc_track(gpu_svc_res_t *table, int cap, int handle,
                          int pid, int dev) {
    if (handle < 0 || handle >= cap) {
        return;
    }
    table[handle].used = 1;
    table[handle].pid = pid;
    table[handle].dev = dev;
}

static void gpu_svc_untrack(gpu_svc_res_t *table, int cap, int handle) {
    if (handle < 0 || handle >= cap) {
        return;
    }
    table[handle].used = 0;
    table[handle].pid = 0;
    table[handle].dev = 0;
}

static int gpu_svc_close_dev(int dev) {
    for (int i = 0; i < GPU_SVC_JOB_MAX; i++) {
        if (g_svc_jobs[i].used && g_svc_jobs[i].dev == dev) {
            (void)gpu_low_job_abort(dev, i);
            gpu_svc_untrack(g_svc_jobs, GPU_SVC_JOB_MAX, i);
        }
    }
    for (int i = 0; i < (int)GPU_LOW_MAX_FENCE; i++) {
        if (g_svc_fences[i].used && g_svc_fences[i].dev == dev) {
            (void)gpu_low_fence_destroy(dev, i);
            gpu_svc_untrack(g_svc_fences, (int)GPU_LOW_MAX_FENCE, i);
        }
    }
    for (int i = 0; i < (int)GPU_LOW_MAX_BO; i++) {
        if (g_svc_bos[i].used && g_svc_bos[i].dev == dev) {
            (void)gpu_low_bo_destroy(dev, i);
            gpu_svc_untrack(g_svc_bos, (int)GPU_LOW_MAX_BO, i);
        }
    }
    if (dev >= 0 && dev < GPU_SVC_DEV_MAX) {
        g_svc_devs[dev].used = 0;
        g_svc_devs[dev].pid = 0;
    }
    return gpu_close(dev);
}

static void gpu_svc_reap_dead(void) {
    for (int i = 0; i < GPU_SVC_DEV_MAX; i++) {
        if (!g_svc_devs[i].used || g_svc_devs[i].pid <= 0) {
            continue;
        }
        if (rt_kill_sig(g_svc_devs[i].pid, 0) < 0) {
            (void)gpu_svc_close_dev(i);
        }
    }
}

static void gpu_print_info(const gpu_info_t *info) {
    char buf[200];
    oa_snprintf(buf, sizeof(buf),
                "[gpu] sc8280xp chip=0x%08x power=0x%03x gmu_rcg=0x%08x "
                "hub_rcg=0x%08x cx_gdsc=0x%08x/0x%08x\n",
                info->chip_id, info->power_state, info->gmu_rcg_cfg,
                info->hub_rcg_cfg, info->cx_gdsc, info->cx_gdsc_hw);
    rt_console_puts(buf);
}

static void op_open(oa_ipc_msg_t *msg) {
    char name[GPU_IPC_NAME_MAX];
    if (gpu_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = GPU_IPC_INVALID;
        return;
    }
    gpu_svc_reap_dead();
    int dev = gpu_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    if (dev < GPU_SVC_DEV_MAX) {
        g_svc_devs[dev].used = 1;
        g_svc_devs[dev].pid = (int)msg->from;
    }
    /* Clients allocate DMA/BO memory with the generic rt_* helpers and
     * import its physical address into gpu-low / gpu surfaces. */
    long token = rt_cap_token(OA_CAP_OBJ_DEVICE, 0);
    if (token > 0) {
        (void)rt_cap_transfer((int)msg->from, (unsigned int)token,
                              0xFFFFFFFFu);
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(oa_ipc_msg_t *msg) {
    int rc = gpu_svc_close_dev((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_info(oa_ipc_msg_t *msg) {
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

static void op_comp_caps(oa_ipc_msg_t *msg) {
    gpu_comp_caps_t caps;
    int rc = gpu_comp_caps((int)msg->words[0], &caps);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = caps.flags;
    msg->words[1] = caps.formats;
    msg->words[2] = caps.max_width;
    msg->words[3] = caps.max_height;
    msg->words[4] = caps.align;
    msg->words[5] = caps.reserved;
    msg->code = 0;
}

static void op_comp_fill(oa_ipc_msg_t *msg) {
    gpu_surface_t dst;
    dst.phys = (unsigned long long)msg->words[1];
    dst.width = GPU_IPC_GEOM_WIDTH(msg->words[2]);
    dst.height = GPU_IPC_GEOM_HEIGHT(msg->words[2]);
    dst.stride = GPU_IPC_SF_STRIDE(msg->words[3]);
    dst.format = GPU_IPC_SF_FORMAT(msg->words[3]);
    gpu_rect_t rect;
    rect.x = GPU_IPC_RECT_X(msg->words[4]);
    rect.y = GPU_IPC_RECT_Y(msg->words[4]);
    rect.width = GPU_IPC_RECT_W(msg->words[4]);
    rect.height = GPU_IPC_RECT_H(msg->words[4]);
    int rc = gpu_comp_fill((int)msg->words[0], &dst, &rect,
                           (unsigned int)msg->words[5]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_comp_blit(oa_ipc_msg_t *msg) {
    gpu_surface_t src;
    src.phys = (unsigned long long)msg->words[1];
    src.width = GPU_IPC_GEOM_WIDTH(msg->words[2]);
    src.height = GPU_IPC_GEOM_HEIGHT(msg->words[2]);
    src.stride = GPU_IPC_SF_STRIDE(msg->words[3]);
    src.format = GPU_IPC_SF_FORMAT(msg->words[3]);
    gpu_rect_t src_rect;
    src_rect.x = GPU_IPC_RECT_X(msg->words[4]);
    src_rect.y = GPU_IPC_RECT_Y(msg->words[4]);
    src_rect.width = GPU_IPC_RECT_W(msg->words[4]);
    src_rect.height = GPU_IPC_RECT_H(msg->words[4]);
    gpu_surface_t dst;
    dst.phys = (unsigned long long)msg->words[5];
    dst.width = GPU_IPC_GEOM_WIDTH(msg->words[6]);
    dst.height = GPU_IPC_GEOM_HEIGHT(msg->words[6]);
    dst.stride = GPU_IPC_SF_STRIDE(msg->words[7]);
    dst.format = GPU_IPC_SF_FORMAT(msg->words[7]);
    gpu_rect_t dst_rect;
    dst_rect.x = GPU_IPC_RECT_X(msg->words[8]);
    dst_rect.y = GPU_IPC_RECT_Y(msg->words[8]);
    dst_rect.width = GPU_IPC_RECT_W(msg->words[8]);
    dst_rect.height = GPU_IPC_RECT_H(msg->words[8]);
    int rc = gpu_comp_blit((int)msg->words[0], &src, &src_rect, &dst,
                           &dst_rect, (unsigned int)msg->words[9]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_comp_sync(oa_ipc_msg_t *msg) {
    int rc = gpu_comp_sync((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_caps(oa_ipc_msg_t *msg) {
    gpu_low_caps_t caps;
    int rc = gpu_low_caps((int)msg->words[0], &caps);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = caps.version;
    msg->words[1] = caps.engines;
    msg->words[2] = caps.flags;
    msg->words[3] = caps.max_bo_size;
    msg->words[4] = caps.max_bo_count;
    msg->words[5] = caps.va_bits;
    msg->code = 0;
}

static void op_low_bo_import(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    gpu_bo_desc_t desc;
    desc.phys = (unsigned long long)msg->words[1];
    desc.size = (unsigned int)msg->words[2];
    desc.flags = (unsigned int)msg->words[3];
    gpu_bo_handle_t bo;
    int rc = gpu_low_bo_import(dev, &desc, &bo);
    if (rc == 0) {
        gpu_svc_track(g_svc_bos, (int)GPU_LOW_MAX_BO, bo,
                      (int)msg->from, dev);
        msg->words[0] = (unsigned long)bo;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_bo_destroy(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int bo = (int)msg->words[1];
    int rc = gpu_low_bo_destroy(dev, bo);
    if (rc >= 0) {
        gpu_svc_untrack(g_svc_bos, (int)GPU_LOW_MAX_BO, bo);
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_bo_gpuva(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int bo = (int)msg->words[1];
    unsigned long long va = 0;
    int rc = gpu_low_bo_gpuva(dev, bo, &va);
    if (rc == 0) {
        msg->words[0] = (unsigned long)va;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_fence_poll(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int fence = (int)msg->words[1];
    int rc = gpu_low_fence_poll(dev, fence);
    if (rc >= 0) {
        msg->words[0] = (unsigned long)rc;
        msg->code = 0;
    } else {
        msg->code = rc;
    }
}

static void op_low_fence_wait(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int fence = (int)msg->words[1];
    unsigned int timeout_ms = (unsigned int)msg->words[2];
    int rc = gpu_low_fence_wait(dev, fence, timeout_ms);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_fence_destroy(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int fence = (int)msg->words[1];
    int rc = gpu_low_fence_destroy(dev, fence);
    if (rc >= 0) {
        gpu_svc_untrack(g_svc_fences, (int)GPU_LOW_MAX_FENCE, fence);
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_status(oa_ipc_msg_t *msg) {
    gpu_low_status_t st;
    int rc = gpu_low_status((int)msg->words[0], &st);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = st.ready;
    msg->words[1] = st.last_error;
    msg->words[2] = st.fault_count;
    msg->words[3] = st.reserved;
    msg->code = 0;
}

static void op_low_param(oa_ipc_msg_t *msg) {
    unsigned long long value = 0;
    int rc = gpu_low_get_param((int)msg->words[0],
                               (unsigned int)msg->words[1], &value);
    if (rc == 0) {
        msg->words[0] = (unsigned long)value;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_bo_cpu_prep(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int bo = (int)msg->words[1];
    unsigned int op = (unsigned int)msg->words[2];
    unsigned int timeout_ms = (unsigned int)msg->words[3];
    int rc = gpu_low_bo_cpu_prep(dev, bo, op, timeout_ms);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_bo_cpu_finish(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int bo = (int)msg->words[1];
    unsigned int op = (unsigned int)msg->words[2];
    int rc = gpu_low_bo_cpu_finish(dev, bo, op);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_job_begin(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    unsigned int engine = (unsigned int)msg->words[1];
    unsigned int flags = (unsigned int)msg->words[2];
    int wait_fence = (int)msg->words[3];
    gpu_job_builder_t job = GPU_JOB_INVALID;
    int rc = gpu_low_job_begin(dev, engine, flags, wait_fence, &job);
    if (rc == 0) {
        gpu_svc_track(g_svc_jobs, GPU_SVC_JOB_MAX, job,
                      (int)msg->from, dev);
        msg->words[0] = (unsigned long)job;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_job_add_cmd(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int job = (int)msg->words[1];
    int cmd_bo = (int)msg->words[2];
    unsigned int cmd_offset = (unsigned int)msg->words[3];
    unsigned int cmd_size = (unsigned int)msg->words[4];
    int rc = gpu_low_job_add_cmd(dev, job, cmd_bo, cmd_offset, cmd_size);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_job_add_bo(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int job = (int)msg->words[1];
    int bo = (int)msg->words[2];
    unsigned int flags = (unsigned int)msg->words[3];
    int rc = gpu_low_job_add_bo(dev, job, bo, flags);
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_job_commit(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int job = (int)msg->words[1];
    gpu_fence_t fence = GPU_FENCE_INVALID;
    int rc = gpu_low_job_commit(dev, job, &fence);
    if (rc == 0) {
        gpu_svc_untrack(g_svc_jobs, GPU_SVC_JOB_MAX, job);
        gpu_svc_track(g_svc_fences, (int)GPU_LOW_MAX_FENCE, fence,
                      (int)msg->from, dev);
        msg->words[0] = (unsigned long)fence;
    }
    msg->code = rc < 0 ? rc : 0;
}

static void op_low_job_abort(oa_ipc_msg_t *msg) {
    int dev = (int)msg->words[0];
    int job = (int)msg->words[1];
    int rc = gpu_low_job_abort(dev, job);
    if (rc >= 0) {
        gpu_svc_untrack(g_svc_jobs, GPU_SVC_JOB_MAX, job);
    }
    msg->code = rc < 0 ? rc : 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} gpu_ipc_op_t;

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} gpu_low_ipc_op_t;

#include "gpu_ipc_dispatch.generated.h"
#include "gpu_low_ipc_dispatch.generated.h"

extern void gpu_log_flush(void);

static void handle_request(oa_ipc_msg_t *msg) {
    gpu_log_flush();
    if ((++g_svc_reap_tick & 127u) == 0) {
        gpu_svc_reap_dead();
    }
    msg->code = 0;
    for (unsigned int i = 0; i < GPU_IPC_DISPATCH_COUNT; i++) {
        if (g_gpu_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_gpu_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    for (unsigned int i = 0; i < GPU_LOW_IPC_DISPATCH_COUNT; i++) {
        if (g_gpu_low_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_gpu_low_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = GPU_IPC_INVALID;
}

int main(void) {
    int dev = gpu_open(0);
    if (dev < 0) {
        rt_console_puts("[gpu] open failed\n");
        rt_exit(1);
        return 1;
    }
    gpu_info_t info;
    if (gpu_info(dev, &info) == 0) {
        gpu_print_info(&info);
    } else {
        rt_console_puts("[gpu] info failed\n");
    }
    int ep = OA_APP_ENDPOINT;
    if (ep <= 0) {
        ep = OA_EP_GPU;
    }
    if (oa_service_register("gpu", 1, ep) != 0) {
        rt_console_puts("[gpu] service register failed\n");
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(ep, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
