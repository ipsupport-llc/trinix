# NTPDATE(8)

## NAME

ntpdate - query an SNTP server and optionally step the system clock

## SYNOPSIS

    ntpdate [-q] [-p PORT] SERVER ...

## DESCRIPTION

**ntpdate** asks up to three IPv4 addresses or host names in order
and uses the first usable reply. It sends one SNTP request per
server and waits up to two seconds for its reply, in addition to
name resolution. The output gives the server and the signed offset
(server time minus local time) in seconds.

By default root steps CLOCK_REALTIME if the offset is at least
100 milliseconds in either direction. Smaller offsets leave the
clock alone. The exchange is unauthenticated. Use a trusted server
and network when setting the clock.

## OPTIONS

- **-q** queries and prints the offset without setting the clock.
  Any user may query.
- **-p** *PORT* selects a UDP port. The default is 123.

## EXIT STATUS

0 for a usable reply and, if needed, a successful clock step.
1 if no usable reply arrives or the clock cannot be set.
2 for incorrect arguments.

## EXAMPLES

    ntpdate -q pool.ntp.org
    ntpdate pool.ntp.org

## STANDARDS

RFC 4330 SNTP version 4, in IPv4 unicast client mode.

## SEE ALSO

date(1), clock_settime(2), resolv.conf(5), rc.conf(5), service(8)
