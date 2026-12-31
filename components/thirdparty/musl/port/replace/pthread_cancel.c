#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include "pthread_impl.h"
#include "atomic.h"
#include "syscall.h"
#include "libuser.h"

long __cancel(void)
{
	pthread_t self = __pthread_self();
	if (!self || !self->cancel) return 0;
	if (self->canceldisable == PTHREAD_CANCEL_ENABLE || self->cancelasync) {
		pthread_exit(PTHREAD_CANCELED);
	}
	self->canceldisable = PTHREAD_CANCEL_DISABLE;
	return -ECANCELED;
}

void __testcancel(void)
{
	pthread_t self = __pthread_self();
	if (self && self->cancel &&
	    self->canceldisable == PTHREAD_CANCEL_ENABLE) {
		__cancel();
	}
}

long __oa_musl_cancel_check(long nr)
{
	if (nr == SYS_close) return 0;
	pthread_t self = __pthread_self();
	if (!self || !self->cancel) return 0;
	if (self->canceldisable == PTHREAD_CANCEL_ENABLE || self->cancelasync) {
		__cancel();
		return -ECANCELED;
	}
	if (self->canceldisable == PTHREAD_CANCEL_MASKED) {
		return -ECANCELED;
	}
	return 0;
}

int pthread_cancel(pthread_t t)
{
	if (!t) return EINVAL;
	if (!t->tid) return ESRCH;
	a_store(&t->cancel, 1);
	if (t == pthread_self()) {
		if (t->canceldisable == PTHREAD_CANCEL_ENABLE &&
		    t->cancelasync) {
			pthread_exit(PTHREAD_CANCELED);
		}
		return 0;
	}
	(void)oa_thread_interrupt((long)t->tid);
	return 0;
}
