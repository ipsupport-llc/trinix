# PAUSE(2)

## NAME

pause - wait for a signal

## SYNOPSIS

    #include <signal.h>

    int pause(void);

## DESCRIPTION

**pause** puts the calling thread to sleep until a signal comes to it
that ends the process or runs a handler. If the signal ends the
process, pause does not return. If a handler runs, pause returns after
it, with EINTR; unlike other calls that wait, it is not made again.

A signal that is ignored, or whose default action is to ignore it,
does not end pause, nor does a stop and the SIGCONT after it: the
sleep goes on. pause is sigsuspend(2) with the thread's mask as it
is.

## EXIT STATUS

-1 with `errno` EINTR, always.

## STANDARDS

POSIX.1.

## SEE ALSO

sigaction(2), sigsuspend(2), alarm(2), kill(2), msleep(2)
