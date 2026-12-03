# MSLEEP(2)

## NAME

msleep, sleep, usleep, nanosleep - sleep for a while

## SYNOPSIS

    #include <unistd.h>

    int msleep(long ms);
    unsigned sleep(unsigned sec);
    int usleep(long us);

    #include <time.h>

    int nanosleep(struct timespec *req, struct timespec *rem);

## DESCRIPTION

**msleep** suspends the calling thread for *ms* milliseconds, measured
by the kernel's clock, which ticks every 10 ms; the sleep ends on the
first tick at or after the deadline.

A signal that runs a handler ends the sleep early, with or without
SA_RESTART (sigaction(2)): msleep then fails with EINTR, also when the
signal was pending already when it was called. A signal that is
ignored does not wake it. *ms* of 0 or less returns at once.

**sleep**, **usleep** and **nanosleep** are libc functions over msleep:
seconds times 1000, microseconds and nanoseconds rounded up to whole
milliseconds. Cut short, sleep returns the seconds not slept (rounded
up), and nanosleep stores the time left in *rem* when it is not null,
to the millisecond.

## EXIT STATUS

msleep, usleep and nanosleep return 0, or -1 and `errno`; sleep
returns 0, or the seconds left.

### Errors

- **EINTR**: a handler ran (msleep, usleep, nanosleep).
- **EINVAL**: nanosleep's *req* has tv_nsec outside 0..999999999 or a
  negative tv_sec.

## STANDARDS

msleep is trinix's own. sleep, usleep (as in POSIX's older editions)
and nanosleep are as in POSIX, with times to the kernel's 10 ms tick.

## SEE ALSO

alarm(2), pause(2), poll(2), sigaction(2), uptime(2), time(2)
