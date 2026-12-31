#include "pthread_impl.h"

int pthread_attr_setscope(pthread_attr_t *a, int scope)
{
	if (!a) return EINVAL;
	switch (scope) {
	case PTHREAD_SCOPE_SYSTEM:
	case PTHREAD_SCOPE_PROCESS:
		a->__u.__i[3*__SU+4] = scope;
		return 0;
	default:
		return EINVAL;
	}
}
