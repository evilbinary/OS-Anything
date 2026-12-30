/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * EL0 display service.  It links the display.v1 user driver (display-bcm2712)
 * directly, owns the display endpoint, paints an initial frame and answers
 * IPC commands for info/fill/flush/set_mode.  No display-specific syscalls are
 * used: the mailbox MMIO page comes from the app MMIO resource mapping, and
 * framebuffer/DMA memory uses the generic rt_map_phys/rt_cache_flush helpers.
 */

#include "display.h"
#include "display_ipc.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "display_ipc_wire.generated.h"

static void display_print_info(const display_info_t *info) {
    char buf[160];
    oa_snprintf(buf, sizeof(buf),
                "[display] bcm2712 hdmi0 %ux%u bpp %u pitch %u fmt %u "
                "fb 0x%x size 0x%x\n",
                info->width, info->height, info->bpp, info->pitch,
                info->format, info->fb_phys, info->fb_size);
    rt_console_puts(buf);
}

static void op_open(oa_ipc_msg_t *msg) {
    char name[DISPLAY_IPC_NAME_MAX];
    if (display_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = DISPLAY_IPC_INVALID;
        return;
    }
    int dev = display_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    /* Allow the client to map the framebuffer through the generic
     * rt_map_phys() capability; it is scoped to this process lifetime. */
    long token = rt_cap_token(OA_CAP_OBJ_DEVICE, 0);
    if (token > 0) {
        (void)rt_cap_transfer((int)msg->from, (unsigned int)token,
                              0xFFFFFFFFu);
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(oa_ipc_msg_t *msg) {
    int rc = display_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_info(oa_ipc_msg_t *msg) {
    display_info_t cur;
    int dev = (int)msg->words[0];
    int rc = display_info(dev, &cur);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = cur.width;
    msg->words[1] = cur.height;
    msg->words[2] = cur.bpp;
    msg->words[3] = cur.pitch;
    msg->words[4] = cur.format;
    msg->words[5] = DISPLAY_IPC_INFO_PACK(cur.fb_phys, cur.fb_size);
    msg->code = 0;
}

static void op_set_mode(oa_ipc_msg_t *msg) {
    int rc = display_set_mode((int)msg->words[0],
                              (unsigned int)msg->words[1],
                              (unsigned int)msg->words[2],
                              (unsigned int)msg->words[3]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_fill(oa_ipc_msg_t *msg) {
    int rc = display_fill((int)msg->words[0],
                          (unsigned int)msg->words[1]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_flush(oa_ipc_msg_t *msg) {
    int rc = display_flush((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_fill_rect(oa_ipc_msg_t *msg) {
    int rc = display_fill_rect((int)msg->words[0],
                               (unsigned int)msg->words[1],
                               (unsigned int)msg->words[2],
                               (unsigned int)msg->words[3],
                               (unsigned int)msg->words[4],
                               (unsigned int)msg->words[5]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_flush_rect(oa_ipc_msg_t *msg) {
    int rc = display_flush_rect((int)msg->words[0],
                                (unsigned int)msg->words[1],
                                (unsigned int)msg->words[2],
                                (unsigned int)msg->words[3],
                                (unsigned int)msg->words[4]);
    msg->code = rc < 0 ? rc : 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} display_ipc_op_t;

#include "display_ipc_dispatch.generated.h"

static void handle_request(oa_ipc_msg_t *msg) {
    msg->code = 0;
    for (unsigned int i = 0; i < DISPLAY_IPC_DISPATCH_COUNT; i++) {
        if (g_display_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_display_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = DISPLAY_IPC_INVALID;
}

int main(void) {
    display_info_t info;
    memset(&info, 0, sizeof(info));
    int dev = display_open(0);
    if (dev >= 0 && display_info(dev, &info) == 0) {
        display_print_info(&info);
        if (display_fill(dev, 0x002060a0U) == 0 && display_flush(dev) == 0) {
            rt_console_puts("[display] bcm2712 fill ok\n");
        } else {
            rt_console_puts("[display] bcm2712 fill failed\n");
        }
        rt_console_puts("[display] microkernel display online\n");
    } else {
        rt_console_puts("[display] microkernel display unavailable\n");
    }
    if (oa_service_register("display", 1, OA_EP_DISPLAY) != 0) {
        rt_console_puts("[display] service register failed\n");
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_DISPLAY, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
