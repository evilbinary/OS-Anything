/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Control-plane service registry client API.  Components call these
 * functions directly; the backend is selected by the linked runtime/profile.
 */

#ifndef OA_SERVICE_CLIENT_H
#define OA_SERVICE_CLIENT_H

#include "service_cap.h"

long oa_service_register(const char *name, int version, int ep);
long oa_service_register_rights(const char *name, int version, int ep,
                                unsigned int rights);
long oa_service_lookup(const char *name, int min_version, int *ep,
                       int *version);
int oa_service_cap_request(const char *name, int min_version,
                           unsigned int rights, service_cap_handle_t *out);
int oa_service_open(const char *name, int min_version, unsigned int rights,
                    oa_iface_t *out);

#endif /* OA_SERVICE_CLIENT_H */
