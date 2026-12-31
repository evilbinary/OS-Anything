#ifndef OA_MUSL_LIMITS_OVERRIDE_H
#define OA_MUSL_LIMITS_OVERRIDE_H
#include_next <limits.h>
#undef PTHREAD_STACK_MIN
#define PTHREAD_STACK_MIN 16384
#ifndef SS_REPL_MAX
#define SS_REPL_MAX 5
#endif
#ifndef _POSIX_SPORADIC_SERVER
#define _POSIX_SPORADIC_SERVER 200809L
#endif
#endif
