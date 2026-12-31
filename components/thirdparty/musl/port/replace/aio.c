/*
 * POSIX AIO runtime for OS-Anything.
 *
 * Operations are queued to a single background worker thread.  This avoids
 * creating one thread per request (which quickly exhausts small thread
 * tables) while preserving EINPROGRESS / completion notification semantics.
 */

#include <fcntl.h>
#include <aio.h>
#include <pthread.h>
#include <limits.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#include "syscall.h"
#include "atomic.h"
#include "pthread_impl.h"
#include "aio_impl.h"

volatile int __aio_fut;

#define OA_AIO_STATE_MAX 512
struct oa_aio_state {
	struct aiocb *cb;
	int used;
	int consumed;
};
static struct oa_aio_state g_aio_states[OA_AIO_STATE_MAX];

struct oa_aio_job {
	struct aiocb *cb;
	int op;
	int fd;
	void *buf;
	size_t len;
	off_t off;
	struct sigevent sev;
	struct oa_aio_job *next;
};

static pthread_mutex_t g_aio_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_aio_cond = PTHREAD_COND_INITIALIZER;
static struct oa_aio_job *g_aio_head;
static struct oa_aio_job *g_aio_tail;
static int g_aio_worker_started;
static int g_aio_fd_cnt;

static struct oa_aio_state *aio_state_lookup(const struct aiocb *cb)
{
	for (int i = 0; i < OA_AIO_STATE_MAX; i++) {
		if (g_aio_states[i].used && g_aio_states[i].cb == cb)
			return &g_aio_states[i];
	}
	return 0;
}

static struct oa_aio_state *aio_state_register(struct aiocb *cb)
{
	struct oa_aio_state *s = aio_state_lookup(cb);
	if (s) {
		s->consumed = 0;
		return s;
	}
	for (int i = 0; i < OA_AIO_STATE_MAX; i++) {
		if (!g_aio_states[i].used) {
			g_aio_states[i].used = 1;
			g_aio_states[i].cb = cb;
			g_aio_states[i].consumed = 0;
			return &g_aio_states[i];
		}
	}
	return 0;
}

static void aio_notify(struct sigevent sev)
{
	if (sev.sigev_notify == SIGEV_SIGNAL) {
		siginfo_t si = {
			.si_signo = sev.sigev_signo,
			.si_value = sev.sigev_value,
			.si_code = SI_ASYNCIO,
			.si_pid = getpid(),
			.si_uid = getuid()
		};
		__syscall(SYS_rt_sigqueueinfo, si.si_pid, si.si_signo, &si);
	}
	if (sev.sigev_notify == SIGEV_THREAD &&
	    sev.sigev_notify_function) {
		sev.sigev_notify_function(sev.sigev_value);
	}
}

static void aio_complete(struct oa_aio_job *job, ssize_t ret, int err)
{
	struct aiocb *cb = job->cb;
	struct sigevent sev = job->sev;
	cb->__ret = ret;
	int prev_err = a_swap(&cb->__err, err);
	if (prev_err != EINPROGRESS)
		__wake(&cb->__err, -1, 1);
	if (a_swap(&__aio_fut, 0))
		__wake(&__aio_fut, -1, 1);
	aio_notify(sev);
}

static void *aio_worker(void *arg)
{
	(void)arg;
	for (;;) {
		pthread_mutex_lock(&g_aio_lock);
		while (!g_aio_head)
			pthread_cond_wait(&g_aio_cond, &g_aio_lock);
		struct oa_aio_job *job = g_aio_head;
		g_aio_head = job->next;
		if (!g_aio_head)
			g_aio_tail = 0;
		pthread_mutex_unlock(&g_aio_lock);

		ssize_t ret = -1;
		int err = EINVAL;
		int fd = job->fd;
		if (fd >= 0) {
			int seekable = lseek(fd, 0, SEEK_CUR) >= 0;
			int append = !seekable ||
				((fcntl(fd, F_GETFL) & O_APPEND) != 0);
			errno = 0;
			switch (job->op) {
			case LIO_READ:
				ret = seekable ? pread(fd, job->buf, job->len,
						       job->off)
					       : read(fd, job->buf, job->len);
				break;
			case LIO_WRITE:
				ret = append ? write(fd, job->buf, job->len)
					     : pwrite(fd, job->buf, job->len,
						      job->off);
				break;
			case O_SYNC:
				ret = fsync(fd);
				break;
			case O_DSYNC:
				ret = fdatasync(fd);
				break;
			default:
				errno = EINVAL;
				ret = -1;
				break;
			}
			err = ret < 0 ? (errno ? errno : EIO) : 0;
		} else {
			ret = -1;
			err = EBADF;
		}
		aio_complete(job, ret, err);
		free(job);
	}
	return 0;
}

static int aio_ensure_worker(void)
{
	if (g_aio_worker_started) {
		return 0;
	}
	pthread_attr_t attr;
	pthread_t td;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	int rc = pthread_create(&td, &attr, aio_worker, 0);
	if (rc) {
		return -1;
	}
	g_aio_worker_started = 1;
	return 0;
}

static int aio_enqueue(struct aiocb *cb, int op)
{
	struct oa_aio_job *job = malloc(sizeof(*job));
	if (!job) {
		errno = EAGAIN;
		return -1;
	}
	job->cb = cb;
	job->op = op;
	job->fd = cb->aio_fildes;
	job->buf = (void *)cb->aio_buf;
	job->len = cb->aio_nbytes;
	job->off = cb->aio_offset;
	job->sev = cb->aio_sigevent;
	job->next = 0;

	pthread_mutex_lock(&g_aio_lock);
	if (aio_ensure_worker() != 0) {
		pthread_mutex_unlock(&g_aio_lock);
		free(job);
		cb->__ret = -1;
		cb->__err = errno = EAGAIN;
		return -1;
	}
	cb->__ret = -1;
	cb->__err = EINPROGRESS;
	if (g_aio_tail)
		g_aio_tail->next = job;
	else
		g_aio_head = job;
	g_aio_tail = job;
	pthread_cond_signal(&g_aio_cond);
	pthread_mutex_unlock(&g_aio_lock);
	return 0;
}

static int submit_io(struct aiocb *cb, int op)
{
	if (!cb) {
		errno = EINVAL;
		return -1;
	}
	if (cb->aio_reqprio < 0) {
		errno = EINVAL;
		cb->__ret = -1;
		cb->__err = EINVAL;
		return -1;
	}
	if (!aio_state_register(cb)) {
		errno = EAGAIN;
		return -1;
	}
	if (cb->aio_fildes < 0) {
		cb->__ret = -1;
		cb->__err = EBADF;
		aio_notify(cb->aio_sigevent);
		return 0;
	}
	return aio_enqueue(cb, op);
}

int aio_read(struct aiocb *cb)
{
	return submit_io(cb, LIO_READ);
}

int aio_write(struct aiocb *cb)
{
	return submit_io(cb, LIO_WRITE);
}

int aio_fsync(int op, struct aiocb *cb)
{
	if (op != O_SYNC && op != O_DSYNC) {
		errno = EINVAL;
		return -1;
	}
	if (!cb) {
		errno = EINVAL;
		return -1;
	}
	if (!aio_state_register(cb)) {
		errno = EAGAIN;
		return -1;
	}
	if (cb->aio_fildes < 0) {
		errno = EBADF;
		cb->__ret = -1;
		cb->__err = EBADF;
		return -1;
	}
	return aio_enqueue(cb, op);
}

ssize_t aio_return(struct aiocb *cb)
{
	struct oa_aio_state *st = cb ? aio_state_lookup(cb) : 0;
	if (!st || st->consumed) {
		errno = EINVAL;
		return -1;
	}
	st->consumed = 1;
	return cb->__ret;
}

int aio_error(const struct aiocb *cb)
{
	struct oa_aio_state *st = cb ? aio_state_lookup(cb) : 0;
	if (!st) {
		return EINVAL;
	}
	a_barrier();
	return cb->__err & 0x7fffffff;
}

int aio_cancel(int fd, struct aiocb *cb)
{
	if (fd < 0) {
		errno = EBADF;
		return -1;
	}
	if (cb && fd != cb->aio_fildes) {
		errno = EINVAL;
		return -1;
	}
	if (fcntl(fd, F_GETFD) < 0) {
		errno = EBADF;
		return -1;
	}
	if (cb) {
		struct oa_aio_state *st = aio_state_lookup(cb);
		if (st && (cb->__err & 0x7fffffff) == EINPROGRESS) {
			return AIO_NOTCANCELED;
		}
	}
	return AIO_ALLDONE;
}

int __aio_close(int fd)
{
	(void)g_aio_fd_cnt;
	if (fd >= 0) {
		struct oa_aio_job *job;
		pthread_mutex_lock(&g_aio_lock);
		for (job = g_aio_head; job; job = job->next) {
			if (job->fd == fd) {
				break;
			}
		}
		pthread_mutex_unlock(&g_aio_lock);
	}
	return fd;
}

void __aio_atfork(int who)
{
	if (who > 0) {
		g_aio_head = 0;
		g_aio_tail = 0;
		g_aio_worker_started = 0;
		g_aio_fd_cnt = 0;
		pthread_mutex_init(&g_aio_lock, 0);
		pthread_cond_init(&g_aio_cond, 0);
	}
}
