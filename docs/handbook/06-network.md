# The network

trinix reaches the network through the emulator: a network card in the
emulated machine, and behind it a gateway in the emulator that uses the
host's network without root privileges (as QEMU's user-mode networking
does). `./trinix.sh` turns it on; `--nonet` leaves the card out.

## Addresses

| address | what |
|---|---|
| 10.0.2.15 | trinix |
| 10.0.2.2 | the gateway; it also stands for the host itself: a connection to it goes to the host's 127.0.0.1 |
| 10.0.2.3 | DNS: queries go to the host's resolver |
| 127.0.0.1 | trinix's own loopback |

At multi-user boot /etc/rc.net gets an address, route and DNS from
DHCP by default. `ifconfig` shows the devices and counters, `route`
the default route, and `netstat` the sockets. See rc.conf(5) for
static settings and dhclient(8) for managing a lease.

## Using it

    ping example.com
    wget https://example.com/            # HTTP and HTTPS (TLS 1.3); -O FILE saves elsewhere
    nc example.com 80                    # a raw TCP connection; nc -l 7777 listens
    ssh alice@example.com                # the ssh client (dropbear's dbclient)
    scp file alice@example.com:          # copies over ssh

wget checks HTTPS certificates against /etc/ssl/certs (Mozilla's
roots); `wget -k` skips the check. A file of trytes that is not plain
bytes (a trinix program) is sent in the byte view: `tbytes`, `nc -T`,
and httpd and wget do it on their own (chapter 4).

## Reaching trinix from the host

The gateway forwards a port of the host's 127.0.0.1 into trinix:

    ./trinix.sh -N 8080:80 -N 2222:22

- **The web server.** `service httpd enable; service httpd start`
  inside, then http://127.0.0.1:8080/ on the host. Pages come from
  /var/www.
- **ssh in.** Set a password (`passwd user`), then `service dropbear
  enable; service dropbear start`, then on the host:

      ssh -p 2222 user@127.0.0.1
      sftp -P 2222 user@127.0.0.1
      scp -P 2222 notes.txt user@127.0.0.1:

  Public keys work as usual, in ~/.ssh/authorized_keys. OpenSSH 9 and
  newer use SFTP for scp by default. On trivm both protocols transfer
  one octet per tryte. Use tbytes(1) to preserve arbitrary trytes.

## Between programs on one machine

Unix-domain sockets (AF_UNIX) connect programs inside trinix by a name
in the file system; `ls -l` shows such a name with an `s`. They carry
any tryte, as a pipe does. C programs use them as on any Unix, Tryton
programs through `socket.AF_UNIX` (/usr/share/doc/examples/sockets.ty).

## Limits

IPv4 only (IPv6 is planned). The gateway does not relay ICMP errors.
IPv4 datagrams can be fragmented and reassembled up to 32 KiB,
including the header. TCP negotiates window scaling with supporting
peers when the larger buffers are available. See docs/NET.md for the
buffer and queue limits.
