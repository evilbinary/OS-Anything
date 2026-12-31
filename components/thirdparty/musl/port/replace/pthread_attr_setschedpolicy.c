#include "pthread_impl.h"
#include <sched.h>

int pthread_attr_setschedpolicy(pthread_attr_t *a, int policy)
{
	if (!a) return EINVAL;
	if (policy != SCHED_OTHER && policy != SCHED_FIFO &&
	    policy != SCHED_RR) {
		return EINVAL;
	}
	a->_a_policy = policy;
	return 0;
}
