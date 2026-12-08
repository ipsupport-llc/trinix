# DNSFWD(8)

## NAME

dnsfwd - a DNS forwarder for the local networks

## SYNOPSIS

    dnsfwd [-d] [-a address] ...

## DESCRIPTION

**dnsfwd** answers DNS queries from the machines of the networks this
one is on, by asking the name servers of /etc/resolv.conf: on a router,
the LAN asks it and it asks the servers DHCP gave the WAN side.

It listens on port 53, UDP and TCP, of every address, or of each
**-a address**. It answers only clients on a directly connected network
or this machine, so a WAN address does not make it a resolver for the
world. A UDP query goes to the first server under an ID of its own; one
unanswered for two seconds goes to the next, and after the last the
client gets SERVFAIL. A client that asks the same again (its own
retransmission, same ID) while the first is out is not forwarded a
second time: the answer to the first goes to it. Each TCP connection is served by a child process,
over TCP to the servers.

Answers are kept for the least TTL of their records (at most a day; a
name that does not exist and an empty answer, a minute), up to 512 of
them, and served from the cache with their TTLs counted down.
/etc/resolv.conf is read again when it changes; its loopback servers and
this machine's own addresses are skipped, so it may name this machine.

- **-d**: log each query to the standard error.

## EXIT STATUS

1 if port 53 cannot be had, 2 for a wrong command line; it does not
stop by itself.

## FILES

/etc/resolv.conf. The `dnsfwd` service starts it at boot with
`dnsfwd_enable="YES"` in rc.conf(5); dhcpd(8) then gives the clients the
router as their name server.

## EXAMPLES

    sysrc dnsfwd_enable=YES
    service dnsfwd start

## STANDARDS

RFC 1035 forwarding, without recursion of its own, DNSSEC validation or
EDNS beyond passing it on.

## SEE ALSO

dhcpd(8), resolv.conf(5), rc.conf(5)
