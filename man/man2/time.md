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
CLOCK_REALTIME gives it, and also stores it at *t* when *t* is
non-null.

**gettimeofday** fills `tv_sec` and `tv_usec` from a single
CLOCK_REALTIME reading, truncating the fraction to microseconds.
*tz* is ignored.

Trinix keeps time in UTC. Root can set CLOCK_REALTIME with
clock_settime(2) or settimeofday(2).

## EXIT STATUS

The seconds. time does not fail; gettimeofday returns 0.

## STANDARDS

POSIX.1. On trivm `time_t` is a 27-trit word, which holds about
±3.8 trillion seconds. The clock advances at millisecond resolution.

## SEE ALSO

clock_settime(2), uptime(2), utime(2), stat(2), msleep(2)
