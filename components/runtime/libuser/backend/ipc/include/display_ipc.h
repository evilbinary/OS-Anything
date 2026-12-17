/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * display.v1 IPC wire protocol.  This is a binding detail; the display.v1
 * ABI is the function-call API in display.h.  The wire ops mirror the
 * display.v1 methods and are dispatched by the generated table in
 * system/display.
 */

#ifndef OA_DISPLAY_IPC_H
#define OA_DISPLAY_IPC_H

#define DISPLAY_IPC_NAME_MAX 16UL

#define DISPLAY_IPC_OP_OPEN 1
#define DISPLAY_IPC_OP_CLOSE 2
#define DISPLAY_IPC_OP_INFO 3
#define DISPLAY_IPC_OP_SET_MODE 4
#define DISPLAY_IPC_OP_FILL 5
#define DISPLAY_IPC_OP_FLUSH 6
#define DISPLAY_IPC_OP_FILL_RECT 7
#define DISPLAY_IPC_OP_FLUSH_RECT 8

#define DISPLAY_IPC_INVALID (-22)
#define DISPLAY_IPC_NO_DEVICE (-6)

/* display_info reply layout: words[0..4] are width, height, bpp, pitch and
 * format; word[5] packs fb_phys in the low 32 bits and fb_size in the high
 * 32 bits so all seven display_info_t fields fit in one IPC message. */
#define DISPLAY_IPC_INFO_PACK(phys, size) \
    ((((unsigned long)(unsigned int)(size)) << 32) | \
     ((unsigned long)(unsigned int)(phys)))
#define DISPLAY_IPC_INFO_FB_PHYS(word) ((unsigned int)((word) & 0xffffffffUL))
#define DISPLAY_IPC_INFO_FB_SIZE(word) \
    ((unsigned int)(((unsigned long)(word) >> 32) & 0xffffffffUL))

#endif /* OA_DISPLAY_IPC_H */
