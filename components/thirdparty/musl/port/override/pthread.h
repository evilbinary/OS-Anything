/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Keep musl's public pthread entry points weak inside the libuser build so
 * applications with their own single-threaded pthread compatibility ABI
 * (for example the upstream Rust NSH runtime) can provide strong overrides
 * without duplicate-symbol conflicts.  musl's internal __pthread_* symbols
 * remain strong and unchanged.
 */

#ifndef OA_MUSL_WEAK_PTHREAD_H
#define OA_MUSL_WEAK_PTHREAD_H

#include_next <pthread.h>

#pragma weak pthread_mutex_init
#pragma weak pthread_mutex_destroy
#pragma weak pthread_mutex_lock
#pragma weak pthread_mutex_trylock
#pragma weak pthread_mutex_unlock
#pragma weak pthread_mutex_timedlock
#pragma weak pthread_mutexattr_init
#pragma weak pthread_mutexattr_destroy
#pragma weak pthread_mutexattr_settype
#pragma weak pthread_mutexattr_setpshared
#pragma weak pthread_mutexattr_setrobust
#pragma weak pthread_cond_init
#pragma weak pthread_cond_destroy
#pragma weak pthread_cond_signal
#pragma weak pthread_cond_broadcast
#pragma weak pthread_cond_wait
#pragma weak pthread_cond_timedwait
#pragma weak pthread_condattr_init
#pragma weak pthread_condattr_destroy
#pragma weak pthread_condattr_setclock
#pragma weak pthread_condattr_setpshared
#pragma weak pthread_rwlock_init
#pragma weak pthread_rwlock_destroy
#pragma weak pthread_rwlock_rdlock
#pragma weak pthread_rwlock_wrlock
#pragma weak pthread_rwlock_tryrdlock
#pragma weak pthread_rwlock_trywrlock
#pragma weak pthread_rwlock_unlock
#pragma weak pthread_once
#pragma weak pthread_self
#pragma weak pthread_equal
#pragma weak pthread_attr_init
#pragma weak pthread_attr_destroy
#pragma weak pthread_attr_setstacksize
#pragma weak pthread_attr_getstacksize
#pragma weak pthread_attr_setdetachstate
#pragma weak pthread_attr_setstack
#pragma weak pthread_attr_getstack
#pragma weak pthread_attr_getguardsize
#pragma weak pthread_getattr_np
#pragma weak pthread_setname_np
#pragma weak pthread_create
#pragma weak pthread_join
#pragma weak pthread_detach
#pragma weak pthread_exit
#pragma weak pthread_key_create
#pragma weak pthread_key_delete
#pragma weak pthread_getspecific
#pragma weak pthread_setspecific

#endif /* OA_MUSL_WEAK_PTHREAD_H */
