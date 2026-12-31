#include "pthread_impl.h"
#include <sched.h>

int pthread_attr_setschedparam(pthread_attr_t *restrict a,
                               const struct sched_param *restrict param)
{
	if (!a || !param) return EINVAL;
	int policy = a->_a_policy;
	int prio = param->sched_priority;
	if (policy == SCHED_FIFO || policy == SCHED_RR) {
		if (prio < 1 || prio > 99) return EINVAL;
	} else if (policy == SCHED_OTHER) {
		if (prio != 0) return EINVAL;
	} else {
		return EINVAL;
	}
	a->_a_prio = prio;
	return 0;
}
