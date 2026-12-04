# SETITIMER(2)

## NAME

setitimer, getitimer - the interval timer: SIGALRM now and again

## SYNOPSIS

    #include <sys/time.h>

    struct itimerval { struct timeval it_interval, it_value; };
    int setitimer(int which, struct itimerval *nv, struct itimerval *ov);
    int getitimer(int which, struct itimerval *v);

    ITIMER_REAL 0

    long _itimer(long which, long *nv, long *ov);   /* the call, 95: [value, interval] in ms */

## DESCRIPTION

The real-time timer counts down in real (wall clock) time and sends
SIGALRM when it reaches zero. If it has an interval, it then starts
again from the interval; otherwise it stops.

**setitimer** sets the timer *which*, which must be ITIMER_REAL, to
expire `nv->it_value` from now and then every `nv->it_interval`. An
`it_value` of zero stops the timer. When *ov* is not null, what was
left of the old setting is stored there first: the time to the next
expiry and the interval (both zero when the timer was not set).

**getitimer** stores the current setting in *v*: the time left to the
next expiry and the interval.

The kernel keeps the timer in milliseconds: a time is rounded up to a
whole millisecond, and the clock looks at the timers on its 10 ms
tick, so SIGALRM comes on the first tick at or after the expiry. A
tick that comes late skips the expiries it missed rather than sending
them all. A value or interval longer than 10^12 ms (about 31 years) is
taken as that.

This is the same timer that alarm(2) sets, in seconds and without an
interval: one replaces the other. The timer belongs to the thread
that set it; the SIGALRM goes to the process (to its main thread
unless that blocks it). It is kept by execve(2), and the child of a
fork(2) starts without one. The default action of SIGALRM ends the
process; catch it with sigaction(2).

The kernel's call is `_itimer(which, nv, ov)` (95), where *nv* and *ov*
point to two words, the value and the interval in milliseconds; a
null *nv* only reads.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *which* is ITIMER_VIRTUAL, ITIMER_PROF or any other than
  ITIMER_REAL; a time is negative, or its `tv_usec` is 1000000 or
  more.
- **EFAULT**: (the call) *nv* or *ov* points outside the process.

## EXAMPLES

    struct itimerval t = { { 0, 100000 }, { 0, 100000 } };   /* every 100 ms */
    signal(SIGALRM, tick);
    setitimer(ITIMER_REAL, &t, 0);

## STANDARDS

POSIX.1 (an XSI feature) with ITIMER_REAL only: ITIMER_VIRTUAL and
ITIMER_PROF give EINVAL. The resolution is the 10 ms tick, and the
longest time is about 31 years. The timer
is per thread where POSIX has one per process. There is no
timer_create.

## SEE ALSO

alarm(2), sigaction(2), sigsuspend(2), pause(2), time(2), msleep(2)
