# TIME(2)

## NAME

time, gettimeofday - the time of day

## SYNOPSIS

    #include <time.h>

    time_t time(time_t *t);

    #include <sys/time.h>

    int gettimeofday(struct timeval *tv, void *tz);

## DESCRIPTION

**time** returns the number of seconds since 1970-01-01 00:00 UTC, as
the machine's clock gives it, and also stores it at *t* when *t* is
not null. The kernel's call (34) takes no argument; libc stores the
value.

**gettimeofday** fills `tv_sec` with the same seconds and `tv_usec`
with the milliseconds of uptime(2) modulo 1000, in microseconds: a
fraction that moves with time but is not aligned with the second.
*tz* is ignored.

trinix keeps time in UTC; there are no time zones. The clock cannot
be set from inside the system.

## EXIT STATUS

The seconds. time does not fail; gettimeofday returns 0.

## STANDARDS

POSIX.1. On trivm `time_t` is a 27-trit word, which holds about
±3.8 trillion: the seconds do not run out. gettimeofday's
microseconds are not exact. There is no settimeofday or stime.

## SEE ALSO

uptime(2), utime(2), stat(2), msleep(2)
