/* signal.c - signal handlers over the kernel's sigaction (97): the
 * action is { handler, mask, flags, trampoline } words. The trampoline
 * __sigtramp (sys.tas) is where a handler returns to. */
#include <signal.h>
#include <errno.h>
#include <unistd.h>
#include <setjmp.h>
#include <pthread.h>

long _sigaction2(long sig, long *act, long *old);
void __sigtramp(void);

/* signal() is BSD's (and glibc's): calls restart, and the signal is
 * blocked while its handler runs */
sighandler_t signal(int sig, sighandler_t h)
{
    long a[4], o[4];
    a[0] = (long)h;
    a[1] = 0;
    a[2] = SA_RESTART;
    a[3] = (long)__sigtramp;
    if (_sigaction2(sig, a, o) < 0) return SIG_ERR;
    return (sighandler_t)o[0];
}

int sigaction(int sig, struct sigaction *act, struct sigaction *old)
{
    long a[4], o[4];
    if (act) {
        a[0] = act->sa_flags & SA_SIGINFO ? (long)act->sa_sigaction : (long)act->sa_handler;
        a[1] = act->sa_mask;
        a[2] = act->sa_flags;
        a[3] = (long)__sigtramp;
    }
    if (_sigaction2(sig, act ? a : 0, o) < 0) return -1;
    if (old) {
        old->sa_mask = o[1];
        old->sa_flags = (int)o[2];
        old->sa_handler = (sighandler_t)o[0];
        old->sa_sigaction = (void (*)(int, siginfo_t *, void *))o[0];
    }
    return 0;
}

int _tkill(int tid, int sig);           /* call 105: a signal for one thread of this process */

/* raise: the signal is for the calling thread (C, POSIX), not for
 * whichever thread of the process the kernel would pick */
int raise(int sig) { return _tkill(gettid(), sig); }

int pthread_kill(struct __pthread *t, int sig)
{
    if (!t || !t->tid) return ESRCH;
    int e = errno;
    int r = _tkill(t->tid, sig);
    int err = r < 0 ? errno : 0;
    errno = e;
    return err;
}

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

/* sigsetjmp's other half (setjmp.h): the flag and the mask after the
 * registers jmp_buf holds */
#define JB ((int)(sizeof(jmp_buf) / sizeof(long)))
void __sigjmp_save(sigjmp_buf env, int save)
{
    env[JB] = save;
    if (save) sigprocmask(SIG_BLOCK, 0, &env[JB + 1]);
}

void siglongjmp(sigjmp_buf env, int val)
{
    if (env[JB]) sigprocmask(SIG_SETMASK, &env[JB + 1], 0);
    longjmp(env, val);
}
