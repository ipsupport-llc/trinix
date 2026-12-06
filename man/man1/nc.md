# NC(1)

## NAME

nc - copy data over a TCP or UDP connection (netcat)

## SYNOPSIS

    nc [-u] [-T] [-w SEC] HOST PORT
    nc -l [-u] [-T] [-w SEC] [-p] PORT

## DESCRIPTION

**nc** connects to PORT on HOST, then copies standard input to the
connection and what comes from the connection to standard output, both
at once. HOST is a name (/etc/hosts, then DNS) or an address.

With **-l** it listens on PORT on every address instead. Over TCP it
takes one client and then works as above; over UDP it waits for the
first datagram, writes it out, and from then on talks to its sender.

Over TCP, the end of standard input closes the sending side of the
connection, and nc goes on printing what the peer sends until the peer
closes. When the peer closes first, nc ends, unless standard input is a
pipe or a file that has not ended: that is still sent to the end. UDP
has no end: after standard input ends, a client without -w exits, and
a listener (or a client with -w) keeps receiving until -w's time runs
out or it is interrupted.

Network data is bytes: a character outside 0..255 goes out modulo 256.
To send a file of trytes (a trinix program on trivm), use -T at both
ends, or tbytes(1).

## OPTIONS

- **-l**: listen on PORT for one client or one sender.
- **-u**: UDP instead of TCP.
- **-T**: send standard input in the byte view of <tbytes.h> and decode
  what comes in, so any tryte survives the trip; both ends need it.
  Over UDP nc encodes at most 368 trytes per datagram on trivm, so
  each datagram fits one Ethernet frame and can be decoded on its own. On riscv64 the view is
  the bytes themselves and -T changes nothing.
- **-w** *SEC*: end when nothing has come in or gone out for SEC
  seconds. It must be the last letter of its word (`-uw 5`, not
  `-wu 5`).
- **-p**: accepted, so that `nc -l -p PORT` works; the port is the
  argument after it either way.
- **-n**, **-v**, **-q**: accepted and ignored.

## EXIT STATUS

0 once a connection was made (or, with -l, a socket was bound), also
when it later failed with a message; 1 when the host is unknown or the
socket, the connection, the bind or the accept failed; 2 for a wrong
command line.

## EXAMPLES

    nc -l 7777 > file                     # one end
    nc otherhost 7777 < file              # the other
    printf 'GET / HTTP/1.0\r\n\r\n' | nc example.com 80
    nc -l -T 7777 > sh                    # a program, in the byte view
    nc -T otherhost 7777 < /bin/sh
    nc -u -w 2 10.0.2.3 53 < query        # one UDP exchange

## STANDARDS

Not in POSIX. The options are a small part of the BSD netcat's: no
-k, -s, -z, -U, -x and the rest; -n, -v and -q are accepted for
scripts written for other versions. -T and the byte view are trinix's
own. Only IPv4.

## SEE ALSO

tbytes(1), wget(1), ping(1), netstat(1), socket(2), tbytes(3),
hosts(5), resolv.conf(5)
