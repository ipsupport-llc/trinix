# PING(1)

## NAME

ping - send ICMP echo requests to a host

## SYNOPSIS

    ping [-c COUNT] [-i MS] [-t TTL] HOST

## DESCRIPTION

**ping** sends an ICMP echo request to HOST (a name from /etc/hosts or
DNS, or an address) once per interval and prints a line for each reply:

    PING 10.0.2.2 (10.0.2.2): 56 data bytes
    64 bytes from 10.0.2.2: icmp_seq=1 ttl=64 time=1 ms

Each request is 64 bytes of ICMP: the 8-byte header and 56 bytes of
data. A reply counts when it answers the request just sent and arrives
within the interval; one that comes later is printed but not counted.
Times are in whole milliseconds, by the system's millisecond clock.

An ICMP error that quotes one of its requests is printed in the form
`From 10.1.0.1 icmp_seq=1 Time to live exceeded`; it does not count as
a reply. It goes on until COUNT requests have been sent, or until it is
interrupted (Ctrl-C); then it prints how many requests were sent, how
many were answered, the loss in percent, and the smallest, the mean
and the largest round-trip time.

ping needs no privileges: it uses an ICMP datagram socket
(`socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP)`), and the kernel adds the
IP header.

## OPTIONS

- **-c** *COUNT*: stop after COUNT requests.
- **-i** *MS*: the interval between requests in milliseconds (1000 by
  default); it is also how long ping waits for each reply.
- **-t** *TTL*: the IPv4 time to live of the requests, 1 through 255
  (64 by default).

## EXIT STATUS

0 when at least one reply came, 1 when none did, 2 for a wrong command
line, an unknown host or a socket that could not be made or used.

## EXAMPLES

    ping -c 3 10.0.2.2
    ping -i 200 example.com

## STANDARDS

Not in POSIX. The output is in the shape of the BSDs' and Linux's
ping, with times in whole milliseconds. Of their options only -c and
-t are here, and -i is in milliseconds, not seconds. There is no flood
mode, no packet size or source address to choose, and no IPv6.

## SEE ALSO

nc(1), netstat(1), ifconfig(8), route(8), socket(2), hosts(5)
