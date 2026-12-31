/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host x86_64 pthread architecture glue.  The host simulator exposes the
 * thread pointer through a software TLS slot instead of a kernel %fs base.
 */

#ifndef OA_MUSL_HOST_X86_64_PTHREAD_ARCH_H
#define OA_MUSL_HOST_X86_64_PTHREAD_ARCH_H

#include <stdint.h>

extern uintptr_t __oa_musl_tp;

static inline uintptr_t __get_tp(void) {
    return (uintptr_t)__oa_musl_tp;
}

#define MC_PC gregs[REG_RIP]

#endif /* OA_MUSL_HOST_X86_64_PTHREAD_ARCH_H */
