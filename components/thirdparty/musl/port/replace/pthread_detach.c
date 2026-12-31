#include "pthread_impl.h"
#include <threads.h>
#include <errno.h>

#define OA_DT_JOINED 7

static int __pthread_detach(pthread_t t)
{
	if (!t) return EINVAL;
	if (t->detach_state == OA_DT_JOINED) return ESRCH;
	if (a_cas(&t->detach_state, DT_JOINABLE, DT_DETACHED) != DT_JOINABLE) {
		return EINVAL;
	}
	return 0;
}

weak_alias(__pthread_detach, pthread_detach);
weak_alias(__pthread_detach, thrd_detach);
