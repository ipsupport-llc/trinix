# NETSTAT(1)

## NAME

netstat - list the Internet sockets and IPv4 forwarding figures

## SYNOPSIS

    netstat [-s]

## DESCRIPTION

**netstat** prints a line for each open Internet socket of the system,
of every process:

    Proto Recv-Q Send-Q Local Address          Foreign Address        State
    tcp        0      0 *:22                   *:*                    LISTEN
    tcp        0      0 10.0.2.15:22           10.0.2.2:51544         ESTABLISHED

- **Proto**: `tcp`, `udp`, or `raw` for the ICMP sockets of ping(1)
  and raw sockets, whose local "port" is the protocol number.
- **Recv-Q**, **Send-Q**: for TCP, the bytes received and not yet read
  by the program, and the bytes not yet sent or acknowledged; for UDP,
  the datagrams waiting to be read, and 0.
- **Local Address**, **Foreign Address**: address:port; `*` stands for
  any address or any port.
- **State**, for TCP: `CLOSED`, `LISTEN`, `SYN_SENT`, `SYN_RECV`,
  `ESTABLISHED`, `FIN_WAIT1`, `FIN_WAIT2`, `CLOSE_WAIT`, `CLOSING`,
  `LAST_ACK` or `TIME_WAIT`, the states of RFC 793.

With **-s** it prints the IPv4 forwarding counters instead:

    ip:
               12 packets forwarded
                1 packets dropped: no route
                1 packets dropped: TTL exceeded

The tables come from the kernel through ioctls on a socket of netstat's
own, so the network module (inet4) must be loaded. Other arguments are
ignored.

## EXIT STATUS

0, or 1 when no socket could be made or the table could not be read.

## STANDARDS

Not in POSIX. This netstat shows the Internet sockets only, with the
columns of the BSD and Linux `netstat -an`, and one group of protocol
statistics with -s. There is no routing table (see route(8)), no
interface counters (see ifconfig(8)), no Unix-domain sockets, no process
names. Addresses are printed as numbers, never looked up. Only IPv4.

## SEE ALSO

nc(1), ping(1), ifconfig(8), route(8), socket(2), ioctl(2)
