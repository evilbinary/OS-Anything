#include "pthread_impl.h"

int pthread_mutex_getprioceiling(const pthread_mutex_t *restrict m,
                                 int *restrict ceiling)
{
	if (!m || !ceiling) return EINVAL;
	int protocol = (m->_m_type >> 16) & 3;
	if (protocol != PTHREAD_PRIO_PROTECT) {
		return EINVAL;
	}
	int c = (m->_m_type >> 8) & 0xff;
	*ceiling = c ? c : 1;
	return 0;
}
