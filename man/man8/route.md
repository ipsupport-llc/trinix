# ROUTE(8)

## NAME

route - show or set the default gateway

## SYNOPSIS

    route
    route add default GATEWAY
    route del default

## DESCRIPTION

trinix's IPv4 routing has one route besides the interfaces' own
subnets: the default gateway. A packet to an address on the subnet of
an interface (its address and netmask, set with ifconfig(8)) goes
straight there; any other goes to the gateway. Packets to 127/8 and
to the machine's own addresses go through the loopback device.

Without arguments **route** prints the gateway as a table of
Destination and Gateway (only the heading when there is none).
`route add default GATEWAY` sets it; `route del default` removes it.
Changing it needs root.

/etc/rc.net sets 10.0.2.2, the emulator's gateway, at boot when the
machine has a network card.

## EXIT STATUS

0 on success, 1 when there is no IPv4 stack or the change was refused,
2 for a wrong command line.

## EXAMPLES

    route
    route add default 10.0.2.2
    route del default

## STANDARDS

Not in POSIX. There is one routing table with a default route and
nothing else: no host or network routes, no metrics, no flush, no
IPv6. /usr/share/doc/reference/NET.md describes the stack.

## SEE ALSO

ifconfig(8), netstat(1), ping(1), rc(8)
