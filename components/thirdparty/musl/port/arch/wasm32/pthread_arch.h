/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * wasm32 pthread architecture glue.  The web runtime is single-threaded and
 * exposes the thread pointer through a software TLS slot, matching the host
 * simulator port.
 */

#ifndef OA_MUSL_WASM32_PTHREAD_ARCH_H
#define OA_MUSL_WASM32_PTHREAD_ARCH_H

#include <stdint.h>

extern uintptr_t __oa_musl_tp;

static inline uintptr_t __get_tp(void) {
    return (uintptr_t)__oa_musl_tp;
}

#define MC_PC gregs[0]

#endif /* OA_MUSL_WASM32_PTHREAD_ARCH_H */
