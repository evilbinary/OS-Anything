#define _GNU_SOURCE
#include "pthread_impl.h"
#include <errno.h>
#include <sys/mman.h>
#include "syscall.h"

#define OA_DT_JOINED 7

static void dummy1(pthread_t t)
{
	(void)t;
}
weak_alias(dummy1, __tl_sync);

static int __pthread_timedjoin_np(pthread_t t, void **res, const struct timespec *at)
{
	int state, cs, r = 0;
	__pthread_testcancel();
	__pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	if (cs == PTHREAD_CANCEL_ENABLE) __pthread_setcancelstate(cs, 0);
	if (!t) {
		r = EINVAL;
	} else if (t == __pthread_self()) {
		r = EDEADLK;
	} else {
		state = t->detach_state;
		if (state == OA_DT_JOINED) {
			r = ESRCH;
		} else if (state == DT_DETACHED) {
			r = EINVAL;
		} else {
			while ((state = t->detach_state) && r != ETIMEDOUT && r != EINVAL) {
				if (state >= DT_DETACHED) {
					r = EINVAL;
					break;
				}
				r = __timedwait_cp(&t->detach_state, state, CLOCK_REALTIME, at, 1);
			}
		}
	}
	__pthread_setcancelstate(cs, 0);
	if (r == ETIMEDOUT || r == EINVAL || r == EDEADLK || r == ESRCH)
		return r;
	__tl_sync(t);
	if (res) *res = t->result;
	if (t->map_base && t->map_size > 4096)
		__munmap(t->map_base, t->map_size - 4096);
	t->detach_state = OA_DT_JOINED;
	return 0;
}

int __pthread_join(pthread_t t, void **res)
{
	return __pthread_timedjoin_np(t, res, 0);
}

static int __pthread_tryjoin_np(pthread_t t, void **res)
{
	if (!t) return EINVAL;
	return t->detach_state==DT_JOINABLE ? EBUSY :
	       (t->detach_state==DT_DETACHED ? EINVAL : __pthread_join(t, res));
}

weak_alias(__pthread_tryjoin_np, pthread_tryjoin_np);
weak_alias(__pthread_timedjoin_np, pthread_timedjoin_np);
weak_alias(__pthread_join, pthread_join);
