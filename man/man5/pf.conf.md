# PF.CONF(5)

## NAME

pf.conf - the rules of the packet filter and NAT

## SYNOPSIS

    /etc/pf.conf

## DESCRIPTION

pfctl(8) reads this file and loads it into inet4's packet filter (the
`pf` service does so at boot when `pf_enable="YES"`). The language is a
subset of OpenBSD's pf.conf from before 4.7: macros, options,
translation rules (nat, rdr) and filter rules (pass, block). `#` starts
a comment; a line ending in `\` goes on in the next.

The filter sees every IPv4 packet that arrives on an interface and
every one that leaves, the forwarded ones twice (in on one interface,
out on the other), except on lo and the interfaces of `set skip`.
Fragments are reassembled before it sees them. For a packet:

1. If it belongs to a state (a connection pf has passed before, either
   way), it passes, translated if the state is a NAT's.
2. Leaving an interface, the first `nat` rule that matches translates
   its source; arriving, the first `rdr` rule its destination.
3. The filter rules see the packet as translated. The **last** rule
   that matches decides, unless a matching rule says `quick`, which
   decides at once. With no rule matching, the packet passes.
4. A pass rule keeps state unless it says `no state`; a translation
   always does. The rest of the connection then passes by step 1,
   answers included, without the rules.

### Macros

    name = "value"

`$name` is replaced by the value in the lines after it.

### Options

    set skip on IFACE | { IFACE ... }
    set block-policy drop | return

`set skip` exempts up to four interfaces (lo always is). With
`block-policy return` every block rule answers as `block return` does.

### Translation

    nat on IFACE [proto PROTO] from SRC [port P] to DST [port P] -> ADDR [port LO:HI]
    rdr on IFACE [proto PROTO] from SRC [port P] to DST [port P] -> ADDR [port P]

`nat` gives packets leaving IFACE the source ADDR; `(IFACE)` means the
interface's address at the time, which follows a DHCP lease. TCP and
UDP get a free source port from 50001-65535 (or LO:HI), ICMP echo a
fresh identifier, so many inside hosts share the address. Answers are
translated back by the state, and so are ICMP errors about the
connection (the error's destination and the header it quotes).

`rdr` sends packets arriving on IFACE to ADDR instead (port forwarding):
`rdr on eth1 proto tcp to (eth1) port 8080 -> 10.0.0.5 port 80`. With a
port range before `->`, ports keep their offset in the new range.

### Filter rules

    pass|block [return|drop] [in|out] [log] [quick] [on [!] IFACE] [inet]
        [proto PROTO] [all | from SRC [port P] to DST [port P]]
        [icmp-type TYPE] [flags F/M | flags any] [keep state | no state]

PROTO is tcp, udp, icmp or a number. An address SRC or DST is `any`,
an address with or without `/prefix`, `(IFACE)` or `IFACE` (the
interface's address), `IFACE:network` (its network), each with an
optional `!` in front. A port P is a number or a name (ssh, http, www,
https, domain, ntp, smtp and the like), `N:M` for a range, `> N`,
`>= N`, `< N`, `<= N`. Ports need proto tcp or udp. ICMP types are
numbers or echoreq, echorep, unreach, timex. `flags S/SA` matches
segments whose SYN is set out of SYN and ACK (a new connection).

Lists in braces, as `proto { tcp udp }` or `port { 22 80 443 }`, make
one rule for each member (and each combination when several lists are
in one rule).

`block return` answers a blocked TCP segment with a RST and anything
else with ICMP unreachable (port unreachable for UDP); `block drop`, the
default, is silent. Neither answers ICMP errors or the machine's own
packets. `log` is accepted and counted; there is no pflog interface.

### States

States expire as pf's do: TCP 30 s while opening, 24 h established, 60 s
closing, 10 s after a RST; UDP 30 s until answered, then 60 s; ICMP
20 s; other protocols 60 s. Each packet of the connection restarts the
clock. The table holds 16,384 states on riscv64 (4,096 on trivm); when it is full, a new connection
that needs one is blocked (`pfctl -s info` counts it). TCP sequence
numbers are not checked.

## EXAMPLES

A NAT router for a LAN on eth0 with an uplink on eth1 (also
/usr/share/doc/examples/pf.conf):

    lan_if = "eth0"
    ext_if = "eth1"
    set block-policy return
    nat on $ext_if from 10.0.0.0/24 to any -> ($ext_if)
    block in on $ext_if
    pass out
    pass in on $lan_if
    pass in on $ext_if proto tcp to ($ext_if) port ssh
    pass in on $ext_if proto icmp icmp-type echoreq

## STANDARDS

OpenBSD's pf.conf, a subset: no tables, anchors, queues, scrub options
(reassembly is always on), route-to, binat, address pools, `self`,
synproxy, port operators `<>` and `><`, sequence checking or IPv6.

## SEE ALSO

pfctl(8), route(8), sysctl(8), rc.conf(5); docs/NET.md "Packet filter"
