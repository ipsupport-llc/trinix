#ifndef _SIGNAL_H
#define _SIGNAL_H
#include <sys/types.h>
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
/* sigaction(2): sa_flags */
#define SA_NOCLDSTOP 1                  /* SIGCHLD: not for a child that stops or continues */
#define SA_SIGINFO 4                    /* call sa_sigaction(sig, &info, context) */
#define SA_RESTART 0x10000000           /* a call the signal interrupts restarts (else EINTR) */
#define SA_RESETHAND 0x20000000         /* the action goes back to SIG_DFL when taken */
#define SA_NODEFER 0x40000000           /* the signal is not blocked while its handler runs */
union sigval { int sival_int; void *sival_ptr; };
typedef struct {
    int si_signo, si_errno, si_code;
    pid_t si_pid;                       /* the sender (SI_USER), the child (SIGCHLD) */
    uid_t si_uid;
    void *si_addr;                      /* a fault's address (the pc for SIGILL, SIGFPE) */
    int si_status;                      /* SIGCHLD: the exit status or the signal */
    long si_band;
    union sigval si_value;
} siginfo_t;
/* si_code */
#define SI_USER 0                       /* kill(2) */
#define SI_TKILL (-6)                   /* pthread_kill(3), to one thread */
#define SI_QUEUE (-1)
#define SI_TIMER (-2)
#define SI_MESGQ (-3)
#define SI_ASYNCIO (-4)
#define SI_KERNEL 0x80                  /* the kernel: alarm, a terminal, a pipe */
#define ILL_ILLOPC 1
#define ILL_ILLOPN 2
#define ILL_ILLADR 3
#define ILL_ILLTRP 4
#define ILL_PRVOPC 5
#define ILL_PRVREG 6
#define ILL_COPROC 7
#define ILL_BADSTK 8
#define FPE_INTDIV 1
#define FPE_INTOVF 2
#define FPE_FLTDIV 3
#define FPE_FLTOVF 4
#define FPE_FLTUND 5
#define FPE_FLTRES 6
#define FPE_FLTINV 7
#define FPE_FLTSUB 8
#define SEGV_MAPERR 1                   /* no mapping there */
#define SEGV_ACCERR 2                   /* a mapping that does not allow it */
#define BUS_ADRALN 1
#define BUS_ADRERR 2
#define BUS_OBJERR 3
#define TRAP_BRKPT 1
#define TRAP_TRACE 2
#define CLD_EXITED 1
#define CLD_KILLED 2
#define CLD_DUMPED 3
#define CLD_TRAPPED 4
#define CLD_STOPPED 5
#define CLD_CONTINUED 6
#define POLL_IN 1
#define POLL_OUT 2
#define POLL_MSG 3
#define POLL_ERR 4
#define POLL_PRI 5
#define POLL_HUP 6
struct sigaction {
    sighandler_t sa_handler;            /* without SA_SIGINFO */
    sigset_t sa_mask;                   /* blocked too while the handler runs */
    int sa_flags;
    void (*sa_sigaction)(int, siginfo_t *, void *);   /* with SA_SIGINFO */
};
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
struct __pthread;                       /* pthread_t, <pthread.h> */
int pthread_kill(struct __pthread *t, int sig);   /* a signal for thread t of this process: 0 or an error number */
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
