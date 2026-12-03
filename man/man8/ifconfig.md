# IFCONFIG(8)

## NAME

ifconfig - show and set the network interfaces

## SYNOPSIS

    ifconfig [-a]
    ifconfig IFACE
    ifconfig IFACE [ADDR] [netmask MASK] [up | down]

## DESCRIPTION

Without arguments (or with -a) **ifconfig** shows every network
interface; with IFACE alone, that one. For each it prints:

- the name, the flags (UP or DOWN, LOOPBACK, RUNNING) and the MTU;
- `inet ADDR netmask MASK`, when it has an IPv4 address;
- `ether` and the MAC address, except on the loopback device;
- the counters: packets and bytes received and dropped, packets and
  bytes sent and send errors.

With more arguments it changes IFACE, taking them in order:

- **ADDR**, a dotted IPv4 address: the interface's address. An
  interface has one.
- **netmask** *MASK*: its netmask.
- **up**, **down**: start or stop the interface.

The interfaces are `lo`, the loopback device (127.0.0.1/8), and `eth0`,
the emulated network card, when the machine has one. ifconfig needs
the IPv4 stack: on trivm it is the module inet4, which /etc/rc.net
loads at boot (see insmod(8)); on riscv64 it is part of the kernel.
Changing an interface needs root.

## EXIT STATUS

0 on success, 1 when there is no IPv4 stack, no such interface, a bad
netmask, or the change was refused, 2 for a wrong command line.

## FILES

- `/etc/rc.net`: sets eth0 up at boot (rc(8)).

## EXAMPLES

    ifconfig
    ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
    ifconfig lo down

## STANDARDS

Not in POSIX. Only IPv4 addresses, one per interface; no aliases, no
broadcast or point-to-point addresses, no MTU or MAC changes, no
IPv6. The network stack is described in
/usr/share/doc/reference/NET.md, and its use in the handbook's
06-network.md.

## SEE ALSO

route(8), netstat(1), ping(1), insmod(8), rc(8), hosts(5),
resolv.conf(5)
