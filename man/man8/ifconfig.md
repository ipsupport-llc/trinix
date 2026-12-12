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
- the counters: packets and bytes received, receive drops, packets and
  bytes sent and send errors.

With more arguments it changes IFACE, taking them in order:

- **ADDR**, a dotted IPv4 address: the interface's address. An
  interface has one.
- **netmask** *MASK*: its netmask.
- **up**, **down**: start or stop the interface.

The interfaces are `lo`, the loopback device (127.0.0.1/8), and `eth0`
(with `eth1` .. `eth3` after it) when an Ethernet driver supplies them.
On the emulator that driver is tnic, one interface per card (trivm -n
and --link, docs/NET.md "Several cards"). On VisionFive 2, gmac supplies eth0 for the port selected at boot
and ifconfig can assign it an address for the local network. ifconfig
uses the inet4 module, which /etc/rc.net loads in multi-user mode. See
insmod(8). Changing an interface needs root.

## EXIT STATUS

0 on success, 1 when there is no IPv4 stack, no such interface, a bad
netmask, or the change was refused, 2 for a wrong command line.

## FILES

- `/etc/rc.net` loads network modules and configures Ethernet
  (rc(8)).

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
