/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Generic per-app instance configuration accessors generated from the
 * AssemblyPlan.  Profiles can attach scalar `config` keys to component
 * instances; generated app code exposes them by instance name and key.
 */

#ifndef OA_CONFIG_H
#define OA_CONFIG_H

const char *oa_instance_config_get(const char *instance, const char *key);
int oa_instance_config_get_int(const char *instance, const char *key,
                               int default_value);

#endif /* OA_CONFIG_H */
