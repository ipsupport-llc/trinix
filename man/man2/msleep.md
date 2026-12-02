# MSLEEP(2)

## NAME

msleep - sleep for a number of milliseconds

## SYNOPSIS

    #include <unistd.h>

    int msleep(long ms);
    unsigned sleep(unsigned sec);
    int usleep(long us);

## DESCRIPTION

**msleep** suspends the calling thread for *ms* milliseconds, measured
by the kernel's clock, which ticks every 10 ms; the sleep ends on the
first tick at or after the deadline.

A signal ends the sleep early. Unlike other calls that wait, msleep
is not run again after the handler: it returns 0 and the rest of the
time is lost. If a signal is already pending when it is called, or
*ms* is 0 or less, it returns at once.

**sleep** and **usleep** are libc functions over msleep: seconds times
1000, and microseconds rounded up to whole milliseconds.

## EXIT STATUS

msleep returns 0. sleep always returns 0, even when a signal cut the
sleep short; usleep returns 0.

## STANDARDS

msleep is trinix's own. sleep and usleep are as in POSIX (usleep as in
its older editions), except that sleep does not report the time left
after a signal.

## SEE ALSO

alarm(2), pause(2), poll(2), uptime(2), time(2)
