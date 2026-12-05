# UPTIME(2)

## NAME

uptime - milliseconds since the system started

## SYNOPSIS

    #include <unistd.h>

    long uptime(void);

## DESCRIPTION

**uptime** returns the milliseconds the kernel's clock has counted
since boot. It does not go backwards and is not changed by the time of
day, so it is the clock to measure intervals with. libc's `clock()`
returns it too.

## EXIT STATUS

The milliseconds. uptime does not fail.

## STANDARDS

uptime is trinix's own; POSIX gets the same from a monotonic clock.
On trivm a long holds about 3.8 trillion milliseconds, some 120
years.

## SEE ALSO

time(2), msleep(2), poll(2), procinfo(2), top(1)
