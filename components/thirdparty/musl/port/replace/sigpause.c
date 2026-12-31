#include <signal.h>
#include <errno.h>

int sigpause(int sig)
{
	sigset_t mask;
	if (sig <= 0 || sig >= _NSIG || (unsigned)sig - 32U < 3) {
		errno = EINVAL;
		return -1;
	}
	sigprocmask(0, 0, &mask);
	sigdelset(&mask, sig);
	return sigsuspend(&mask);
}
