# DHCPD(8)

## NAME

dhcpd - the DHCP server

## SYNOPSIS

    dhcpd [-dnr] [-c file] [-l file] interface ...

## DESCRIPTION

**dhcpd** gives the machines of the networks on the named interfaces
their addresses and settings (RFC 2131 and 2132): a router's LAN side,
or a network of its own. The networks and their ranges are in
dhcpd.conf(5); each interface's address picks its subnet there.

A client's DISCOVER is answered with an OFFER of its fixed address (a
`host` of the subnet), else the address it had before, the one it asks
for or the first free one of the range (addresses never leased first,
then the one that expired longest ago); the offer is held for a minute.
REQUEST gets ACK or NAK, RELEASE frees the lease, DECLINE (the address
is in use by some other machine) sets it aside for a lease time, and
INFORM gets the settings alone. Replies are broadcast, or sent to the
client's address when it has one. Relayed requests are not served.

The options given are the netmask, the routers (by default the
interface's own address), the name servers (by default those of
/etc/resolv.conf, or with **-r** the interface's address, for a router
that runs dnsfwd(8)), the domain name, the lease time and the renewal
and rebinding times (half and seven eighths of it).

Leases live in the lease file, written in full on every change, so a
restart keeps them. Leases granted, refused, released and declined go
to syslog at the notice level, which syslogd(8) keeps by default;
offers and INFORM at the info level. Without a syslogd the records go
to the console.

- **-c file**: the configuration (default /etc/dhcpd.conf).
- **-d**: log to the standard error too.
- **-l file**: the lease file (default /var/db/dhcpd.leases).
- **-n**: check the configuration and exit.
- **-r**: the clients' name server is this router (dnsfwd(8)).

Each interface gets a socket of its own on port 67, so the same
machine can serve one network and be a DHCP client (dhclient(8)) on
another.

## EXIT STATUS

0 when stopped by a signal or after -n with a good file; 1 on an error
in the file or on an interface without an address or subnet; 2 for a
wrong command line.

## FILES

/etc/dhcpd.conf; /var/db/dhcpd.leases, one lease a line: the address,
the client's hardware address (or `declined`), the end in seconds since
1970 and the name the client gave; /usr/share/doc/examples/dhcpd.conf.
The `dhcpd` service starts it at boot with `dhcpd_enable="YES"` and
`dhcpd_ifaces` in rc.conf(5), with -r when `dnsfwd_enable` is YES.

## EXAMPLES

A router serving its LAN on eth1:

    sysrc ifconfig_eth1="inet 192.168.77.1 netmask 255.255.255.0 up"
    cp /usr/share/doc/examples/dhcpd.conf /etc/dhcpd.conf
    sysrc dhcpd_enable=YES dhcpd_ifaces=eth1 dnsfwd_enable=YES
    service dnsfwd start; service dhcpd start
    cat /var/db/dhcpd.leases

## STANDARDS

RFC 2131 and RFC 2132, without relays (giaddr), option 82, BOOTP-only
clients or failover.

## SEE ALSO

dhcpd.conf(5), dnsfwd(8), dhclient(8), pf.conf(5), rc.conf(5), syslogd(8)
