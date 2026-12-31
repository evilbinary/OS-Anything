#ifndef OA_MUSL_LIMITS_OVERRIDE_H
#define OA_MUSL_LIMITS_OVERRIDE_H
#include_next <limits.h>
#undef PTHREAD_STACK_MIN
#define PTHREAD_STACK_MIN 16384
#endif
