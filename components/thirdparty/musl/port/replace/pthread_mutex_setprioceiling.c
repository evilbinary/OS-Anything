#include "pthread_impl.h"

int pthread_mutex_setprioceiling(pthread_mutex_t *restrict m, int ceiling,
                                 int *restrict old)
{
	if (!m) return EINVAL;
	int protocol = (m->_m_type >> 16) & 3;
	if (protocol != PTHREAD_PRIO_PROTECT) {
		return EINVAL;
	}
	if (ceiling < 1 || ceiling > 99) {
		return EINVAL;
	}
	if (old) {
		int prev = (m->_m_type >> 8) & 0xff;
		*old = prev ? prev : 1;
	}
	m->_m_type = (m->_m_type & ~(0xff << 8)) | (ceiling << 8);
	return 0;
}
