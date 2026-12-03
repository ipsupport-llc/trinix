#ifndef _SIGNAL_H
#define _SIGNAL_H
#define NSIG 32
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGBUS 7
#define SIGSYS 31
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXCPU 24
#define SIGXFSZ 25
#define SIGVTALRM 26
#define SIGPROF 27
#define SIGPOLL 29
#define SIGPWR 30
#define SIGABRT 6
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGWINCH 28
typedef void (*sighandler_t)(int);
typedef long sig_atomic_t;
typedef long sigset_t;
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)
#define SA_RESTART 0x10000000
#define SA_NOCLDSTOP 1                  /* accepted, not honored: a stop or continue sends SIGCHLD too */
struct sigaction { sighandler_t sa_handler; sigset_t sa_mask; int sa_flags; };
sighandler_t signal(int sig, sighandler_t h);
int sigaction(int sig, struct sigaction *act, struct sigaction *old);
int kill(int pid, int sig);
int raise(int sig);
int sigemptyset(sigset_t *s);
int sigaddset(sigset_t *s, int sig);
int sigfillset(sigset_t *s);
int sigdelset(sigset_t *s, int sig);
int sigismember(sigset_t *s, int sig);
int sigprocmask(int how, sigset_t *set, sigset_t *old);
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
int pthread_sigmask(int how, sigset_t *set, sigset_t *old);
int sigsuspend(sigset_t *mask);
int sigpending(sigset_t *set);
/* sigprocmask/pthread_sigmask: a mask per thread, inherited by new
 * threads, fork and exec. A blocked signal stays pending (sigpending)
 * until it is unblocked; SIGKILL and SIGSTOP are never blocked.
 * sigsuspend(m) waits with mask m until a signal is taken; the handler
 * runs with the old mask back, then sigsuspend returns -1, EINTR. */
unsigned alarm(unsigned sec);
int pause(void);
int killpg(int pgrp, int sig);
#endif
