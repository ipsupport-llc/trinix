/* signal.c - signal handlers over the kernel's sigaction (35). The
 * trampoline __sigtramp (sys.tas) is where a handler returns to. */
#include <signal.h>
#include <errno.h>
#include <unistd.h>

long _sigaction(long sig, long handler, long tramp);
void __sigtramp(void);

sighandler_t signal(int sig, sighandler_t h)
{
    long old = _sigaction(sig, (long)h, (long)__sigtramp);
    return old == -1 ? SIG_ERR : (sighandler_t)old;
}

int sigaction(int sig, struct sigaction *act, struct sigaction *old)
{
    long prev;
    if (act) prev = _sigaction(sig, (long)act->sa_handler, (long)__sigtramp);
    else {
        prev = _sigaction(sig, 0, (long)__sigtramp);    /* read: set back below */
        if (prev != -1) _sigaction(sig, prev, (long)__sigtramp);
    }
    if (prev == -1) return -1;
    if (old) { old->sa_handler = (sighandler_t)prev; old->sa_mask = 0; old->sa_flags = SA_RESTART; }
    return 0;
}

int raise(int sig) { return kill(getpid(), sig); }

/* signal sets: bit s for signal s, as the kernel's mask (sigctl.c) */
static int badsig(int sig) { return sig <= 0 || sig >= NSIG; }
int sigemptyset(sigset_t *s) { *s = 0; return 0; }
int sigfillset(sigset_t *s) { *s = (1L << NSIG) - 2; return 0; }
int sigaddset(sigset_t *s, int sig)
{
    if (badsig(sig)) { errno = EINVAL; return -1; }
    *s |= 1L << sig;
    return 0;
}
int sigdelset(sigset_t *s, int sig)
{
    if (badsig(sig)) { errno = EINVAL; return -1; }
    *s &= ~(1L << sig);
    return 0;
}
int sigismember(sigset_t *s, int sig)
{
    if (badsig(sig)) { errno = EINVAL; return -1; }
    return (int)((*s >> sig) & 1);
}

long _sigmask(long how, long set);
long _sigsuspend(long mask);

/* the calling thread's mask */
int sigprocmask(int how, sigset_t *set, sigset_t *old)
{
    long o = _sigmask(set ? how : SIG_BLOCK, set ? *set : 0);   /* blocking nothing reads it */
    if (o < 0) return -1;                   /* the mask is never negative */
    if (old) *old = o;
    return 0;
}

int pthread_sigmask(int how, sigset_t *set, sigset_t *old)
{
    int e = errno, r = sigprocmask(how, set, old) < 0 ? errno : 0;
    errno = e;
    return r;
}

int sigpending(sigset_t *s)
{
    *s = _sigmask(3, 0);
    return 0;
}

int sigsuspend(sigset_t *mask) { return (int)_sigsuspend(*mask); }   /* always -1, EINTR */

int killpg(int pgrp, int sig) { return kill(-pgrp, sig); }
