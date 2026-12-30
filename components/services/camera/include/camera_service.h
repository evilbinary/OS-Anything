/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 camera service core interface.  The process main under system/camera
 * owns the generated endpoint and request loop; this library manages
 * per-client SHM sessions and camera.v1 request dispatch.
 */

#ifndef OA_CAMERA_SERVICE_H
#define OA_CAMERA_SERVICE_H

int camera_service_init(void);
int camera_service_handle(void *msg);

#endif /* OA_CAMERA_SERVICE_H */
