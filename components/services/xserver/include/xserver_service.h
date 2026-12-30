/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 XWin window-manager/rendering service core interface.
 *
 * This library is extracted from duck/modules/xwin and owns the window tree,
 * title/border decorations, compositing, cursor, event queues and IPC request
 * handling.  The EL0 process entry under system/xserver owns the generated
 * endpoint and request loop, mirroring the services/block + system/block and
 * services/vfs + system/vfs split.
 */

#ifndef OA_XSERVER_SERVICE_H
#define OA_XSERVER_SERVICE_H

/*
 * Monotonic millisecond clock and FPS accounting resolve the runtime.v1
 * TIME iface (OA_IFACE_TIME) from runtime_default(); the process entry
 * bootstraps the runtime (runtime-user for EL0 process, runtime-kernel /
 * mono-posix default for kernel-domain builds).  The core never calls
 * libuser (oa_*) or a platform timer directly.
 */

/* Initialize the window manager: open/configure the display.v1 framebuffer
 * and initialize USB HID input.  Returns 0 on completion (display failures
 * are logged and leave the service able to answer IPC). */
int xserver_service_init(void);

/* Handle one oa_ipc_msg_t xserver IPC request.  Fills reply words/code and
 * returns the reply code.  `msg` is a void* to avoid exposing oa_ipc_msg_t in
 * this header. */
int xserver_service_handle(void *msg);

/* Poll USB HID input and composite/present dirty frames.  Call periodically
 * from the process request loop.  Returns non-zero while recent input is
 * active so the caller can shorten its sleep interval. */
int xserver_service_poll(void);

#endif /* OA_XSERVER_SERVICE_H */
