# ALARM(2)

## NAME

alarm - send SIGALRM after a number of seconds

## SYNOPSIS

    #include <signal.h>

    unsigned alarm(unsigned sec);

## DESCRIPTION

**alarm** arranges for SIGALRM to be sent to the calling process
*sec* seconds from now, replacing any alarm set before. `alarm(0)`
cancels the alarm.

The alarm is the real-time interval timer of setitimer(2) without an
interval: alarm replaces a setting made with setitimer, and the
other way round, and `alarm(0)` stops an interval timer too. The
kernel's clock checks the timer on its 10 ms tick. More than 10^9
seconds (about 31 years) is taken as that. The default action
of SIGALRM ends the process; catch it with sigaction(2).

The alarm is kept by execve(2) and not inherited by fork(2). Each
thread has its own timer, so an alarm set by one thread is not seen,
or replaced, by another; the SIGALRM goes to the process, to its main
thread unless that one blocks it (sigprocmask(2)).

## EXIT STATUS

The seconds that were left of the previous alarm, rounded up; 0 if
there was none. alarm does not fail.

## STANDARDS

POSIX.1, except that the alarm belongs to the calling thread rather
than to the process.

## SEE ALSO

setitimer(2), sigaction(2), pause(2), sigsuspend(2), msleep(2), kill(2)
