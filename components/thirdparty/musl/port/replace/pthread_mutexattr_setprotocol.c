#include "pthread_impl.h"

int pthread_mutexattr_setprotocol(pthread_mutexattr_t *a, int protocol)
{
	if (!a) return EINVAL;
	if (protocol != PTHREAD_PRIO_NONE &&
	    protocol != PTHREAD_PRIO_INHERIT &&
	    protocol != PTHREAD_PRIO_PROTECT) {
		return EINVAL;
	}
	a->__attr = (a->__attr & ~(3U << 16)) | ((unsigned)protocol << 16);
	if (protocol == PTHREAD_PRIO_PROTECT &&
	    (((a->__attr >> 8) & 0xffU) == 0)) {
		a->__attr |= 1U << 8;
	}
	return 0;
}
