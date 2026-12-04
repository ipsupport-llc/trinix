/* sigctl.c - signal masks, sigsuspend, the interval timer and
 * sched_yield (docs/OS.md "Signal masks and timers").
 *
 * A thread's mask is a flag per signal (struct proc's sigmask); user
 * space sees it as a word with bit s for signal s, as <signal.h>'s
 * sigset_t. signal.c leaves a blocked signal pending and does not wake
 * a sleeper for it. sigsuspend sets a mask for the sleep; the old one
 * comes back when a handler is about to run (signal.c deliver_signals),
 * so the handler runs with it, and the call returns EINTR after the
 * handler. Until then the call restarts as other waits do: a signal that
 * is ignored, or one that stops the process, leaves it waiting.
 */
#include "kernel.h"

#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SIG_PENDING 3                   /* not POSIX's: sigpending() */
#define ITIMER_REAL 0

/* the mask as a word: bit s for signal s (arithmetic, so the same on
 * both machines and with no bit helpers) */
long sig_maskword(struct proc *p)
{
    long m = 0, b = 1;
    for (int s = 0; s < NSIG; s++, b *= 2) if (s && p->sigmask[s]) m += b;
    return m;
}

/* bit s of m as two's complement (a full set may come as -1); also
 * sigaction's flags (SAB_*) */
int sig_bit(long m, int s)
{
    for (int k = 0; k < s; k++) m = m < 0 ? (m - 1) / 2 : m / 2;   /* floor */
    return (int)(m % 2 != 0);
}

/* SIGKILL and SIGSTOP cannot be blocked: they stay 0 */
void sig_setmask(struct proc *p, long m)
{
    for (int s = 1; s < NSIG; s++) p->sigmask[s] = (char)(s != SIGKILL && s != SIGSTOP && sig_bit(m, s));
}

static long pending_word(struct proc *p)
{
    long m = 0, b = 1;
    for (int s = 0; s < NSIG; s++, b *= 2) if (s && p->sigpend[s]) m += b;
    return m;
}

/* sigmask(how, set) -> the old mask; SIG_PENDING returns the pending set */
static long sys_sigmask(long how, long set)
{
    long old = sig_maskword(cur);
    if (how == SIG_PENDING) return pending_word(cur);
    if (how == SIG_SETMASK) sig_setmask(cur, set);
    else if (how == SIG_BLOCK || how == SIG_UNBLOCK) {
        for (int s = 1; s < NSIG; s++)
            if (sig_bit(set, s) && s != SIGKILL && s != SIGSTOP) cur->sigmask[s] = (char)(how == SIG_BLOCK);
    } else return -EINVAL;
    return old;
}

/* sigsuspend(mask), and pause() with the mask as it is: sleep with mask
 * until a handler is to run. The record (sus, sus_old) stays over the
 * restarts; deliver_signals ends it, puts the old mask back and sets
 * the frame to return EINTR, so the handler's frame holds that return. */
long sig_suspend(long m)
{
    if (!cur->sus) {
        cur->sus_old = sig_maskword(cur);
        cur->sus = 1;
    }
    sig_setmask(cur, m);
    sleep_on(-3);
    return 0;                           /* blocked is set: the TRAP runs again */
}

/* when an alarm ms from now is due. Longer than ALARM_MAX (about 31
 * years) is that: the sum, and the interval's reloads (proc.c
 * timer_tick), then stay far from overflowing on both machines */
#define ALARM_MAX 1000000000000L
long alarm_due(long now, long ms) { return now + (ms > ALARM_MAX ? ALARM_MAX : ms); }

/* itimer(which, new[2], old[2]): the value and the interval, in ms.
 * ITIMER_REAL only; it shares the thread's alarm (alarm() sets it with
 * no interval). new 0 only reads. */
static long sys_itimer(long which, long nva, long ova)
{
    long now = clock_ms(), o[2], n[2];
    if (which != ITIMER_REAL) return -EINVAL;
    o[0] = cur->alarm_at ? (cur->alarm_at > now ? cur->alarm_at - now : 1) : 0;
    o[1] = cur->alarm_at ? cur->alarm_itv : 0;
    if (nva) {
        if (copyin(cur, (char *)n, nva, sizeof n) < 0) return -EFAULT;
        if (n[0] < 0 || n[1] < 0) return -EINVAL;
    }
    if (ova && copyout(cur, ova, (char *)o, sizeof o) < 0) return -EFAULT;
    if (nva) {
        cur->alarm_at = n[0] ? alarm_due(now, n[0]) : 0;
        cur->alarm_itv = n[0] ? alarm_due(0, n[1]) : 0;
    }
    return 0;
}

long sys_sigctl(long num, long a1, long a2, long a3)
{
    switch (num) {
    case 93: return sys_sigmask(a1, a2);
    case 94: return sig_suspend(a1);
    case 95: return sys_itimer(a1, a2, a3);
    case 96: need_resched = 1; return 0;           /* sched_yield: the next runnable thread first */
    }
    return -ENOSYS;
}
