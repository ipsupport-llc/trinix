# ROUTE(8)

## NAME

route - show or change the IPv4 routes

## SYNOPSIS

    route [show]
    route add default GATEWAY [dev IFACE]
    route add -net NET/PREFIX GATEWAY [dev IFACE]
    route add -net NET -netmask MASK GATEWAY [dev IFACE]
    route add -host ADDRESS GATEWAY [dev IFACE]
    route del|delete default | -net NET/PREFIX | -net NET -netmask MASK | -host ADDRESS

## DESCRIPTION

trinix's IPv4 routing table has the interfaces' connected subnets and
up to 16 static routes. A packet to an address on the subnet of an
interface (its address and netmask, set with ifconfig(8)) goes straight
there. A static route sends its destination network to GATEWAY; the
default route is 0.0.0.0/0 and a host route is a /32. The longest
matching prefix wins, and a connected subnet wins over a static route
of the same length. Packets to 127/8 and to the machine's own addresses
go through the loopback device.

Without arguments, or with **show**, **route** prints the table:

    Destination     Gateway         Netmask         Iface  Flags
    10.0.2.0        -               255.255.255.0   eth0   UC
    default         10.0.2.2        0.0.0.0         eth0   USG
    10.9.0.7        10.0.2.5        255.255.255.255 eth0   USGH

The flags are `U` (up), `C` for a connected subnet, `S` for a static
route, `G` for a route through a gateway and `H` for a host route.
`dev IFACE` ties a new route to an interface; without it the kernel
picks the interface whose connected subnet holds the gateway each time
the route is used, so a route added before its interface has an
address works once it has one.

The forms are FreeBSD's, so a route can be written either as
`-net 10.2.0.0/24` or as `-net 10.2.0.0 -netmask 255.255.255.0`; the
network part is taken from the address (10.2.0.9/24 is 10.2.0.0/24).
Changing the table needs root. A duplicate route is refused, and so are
a netmask that is not contiguous, a full table and a loopback, multicast
or broadcast gateway.

The routes are not the machine's forwarding: a machine with two
interfaces passes packets between them only with
`net.inet4.ip.forwarding` set to 1 (sysctl(8); `gateway_enable="YES"` in
rc.conf(5) sets it at boot).

## EXIT STATUS

0 on success, 1 when there is no IPv4 stack or the change was refused,
2 for a wrong command line.

## FILES

/etc/rc.conf (rc.conf(5)) sets the routes at boot, after the interfaces
(/etc/defaults/rc.net):

    defaultrouter="10.0.2.2"
    static_routes="lan2 printer"
    route_lan2="-net 10.2.0.0/24 10.1.0.1"
    route_printer="-host 10.9.0.7 10.0.2.5"
    gateway_enable="YES"

A boot argument `ip=client::gateway:netmask::interface:off` gives the
default route instead of defaultrouter. dhclient(8) replaces the default
route from a lease.

## EXAMPLES

    route
    route add default 10.0.2.2
    route add -net 10.2.0.0/24 10.1.0.1 dev eth0
    route add -host 10.9.0.7 10.0.2.5
    route delete -net 10.2.0.0/24
    route del default

## STANDARDS

Not in POSIX. The commands follow FreeBSD's route; there are no metrics,
no route flush, no `change` and no IPv6. /usr/share/doc/reference/NET.md
describes the stack.

## SEE ALSO

ifconfig(8), dhclient(8), netstat(1), ping(1), pfctl(8), rc.conf(5), sysctl(8)
