# CLOCK_SETTIME(2)

## NAME

clock_settime, clock_gettime, settimeofday - set or read a system clock

## SYNOPSIS

    #include <time.h>

    int clock_settime(clockid_t id, const struct timespec *ts);
    int clock_gettime(clockid_t id, struct timespec *ts);

    #include <sys/time.h>

    int settimeofday(const struct timeval *tv, const void *tz);

## DESCRIPTION

**clock_settime** sets CLOCK_REALTIME to the seconds since
1970-01-01 00:00 UTC and nanoseconds in *ts*. The new wall time
takes effect immediately and advances with uptime. The setting lasts
until reboot or another step. Only root outside a jail may set it.

**settimeofday** does the same with seconds and microseconds in *tv*.
Pass null for *tz*.

**clock_gettime** reads CLOCK_REALTIME, the same clock used by time(2)
and gettimeofday(2). CLOCK_MONOTONIC and CLOCK_BOOTTIME both read the
time since power-on, at millisecond resolution. Stepping realtime
does not change uptime or kernel timeouts.

Libc uses system calls 103 (read) and 104 (set) for realtime. Each
takes a timestamp pointer. The setter also takes a flag for
microseconds (1) or nanoseconds (0).

## EXIT STATUS

0 on success. On error, -1 with errno set.

### Errors

- **EINVAL** for an unsupported clock ID, a nanosecond field outside
  0 to 999999999, a microsecond field outside 0 to 999999, or a
  non-null *tz* passed to settimeofday.
- **EPERM** if the caller lacks permission to set the clock.
- **EFAULT** for an invalid realtime timespec address or a null
  timestamp pointer.

## STANDARDS

POSIX.1 specifies clock_gettime and clock_settime. CLOCK_BOOTTIME
and settimeofday are extensions.

## SEE ALSO

date(1), ntpdate(8), time(2), uptime(2)
