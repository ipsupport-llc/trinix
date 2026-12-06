# DATE(1)

## NAME

date - print or set the date and time

## SYNOPSIS

    date [-u] [-d SECONDS] [+FORMAT]
    date [-u] MMDDhhmm[[CC]YY]
    date [-u] -s "YYYY-MM-DD HH:MM:SS"

## DESCRIPTION

**date** prints the current date and time, or the time -d gives, as
`Tue Dec  1 14:05:09 UTC 2026`, or as FORMAT says when an argument
starts with `+`. In FORMAT a `%` and a letter stand for a part of the
date; everything else is printed as it is:

| conversion | what |
|---|---|
| %Y, %y | the year: 2026, 26 |
| %m | the month, 01 to 12 |
| %d, %e | the day of the month: 01, or 1 with a space before it |
| %H, %M, %S | the hour (00 to 23), the minute, the second |
| %j | the day of the year, 001 to 366 |
| %a, %b (or %h) | the weekday and the month: Tue, Dec |
| %F, %T, %R | %Y-%m-%d, %H:%M:%S, %H:%M |
| %c | the default format without the zone |
| %s | the seconds since 1970-01-01 00:00 UTC |
| %Z | the time zone: always UTC |
| %% | a % |

Root can set the clock with MMDDhhmm in UTC. Supply month, day, hour
and minute, then optionally the year as YY (69 to 99 are 1969 to
1999, the rest 2000 to 2068) or CCYY. With no year, date uses the
current year. Seconds are set to zero.

## OPTIONS

- **-d** *SECONDS*: use this time, in seconds since 1970-01-01 00:00
  UTC, instead of the current one.
- **-s** *TIME*: set the clock as root with a full UTC date and time.
  The date and time may be separated by a space or `T`.
- **-u**: print the time in UTC.

## EXIT STATUS

0, or 1 on a bad argument or when the clock cannot be set.

## EXAMPLES

    date
    date +%F                  # 2026-12-01
    date '+%H:%M on %a'
    date -d 0 +%c             # Thu Jan  1 00:00:00 1970
    date +%s                  # seconds since the epoch
    date -s "2026-12-01 14:05:09"   # set UTC as root

## STANDARDS

POSIX date with the -d and -s extensions.

On trinix the time is kept in UTC and there are no time zones: TZ is
not read and -u changes nothing. The conversions are those of the
table; another `%` sequence is printed as it is.

## SEE ALSO

cal(1), uptime(1), clock_settime(2), time(2), ntpdate(8)
