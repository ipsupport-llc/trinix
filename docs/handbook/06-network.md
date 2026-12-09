# The network

trinix speaks IPv4 over Ethernet cards. In the emulator a card is
behind a gateway that uses the host's network without root privileges
(as QEMU's user-mode networking does), behind a TAP device, or on a
wire shared with other emulators; on a board it is the board's own
Ethernet port. The same commands work on all of them: `ifconfig`,
`route`, `netstat`, `ping`, the services, the router.

## The cards

| how | what trinix gets |
|---|---|
| `./trinix.sh` (or `trinix run`) | card 0 behind the emulator's gateway: the host's network, DHCP, DNS |
| `--nonet` | no card |
| `-N HOSTPORT:PORT` | the gateway, and the host's 127.0.0.1:HOSTPORT forwarded to trinix's PORT |
| `--tap IF` (Linux) | card 0 on the host's TAP device IF: a real segment, the host's bridge or router behind it |
| `--link DIR` (the emulator, `trinix.sh`) | one more card on the "hub" DIR, a wire shared with every emulator started with the same DIR |
| a VisionFive 2 | eth0 (1 Gb/s) and eth1 (100 Mb/s), the board's two ports |

The kernel names the cards eth0, eth1, ... in that order. A machine
has up to four. `ifconfig` shows each one with its address, MAC and
counters; `ifconfig eth0 down` and `up` take it off the wire and back.

## Getting an address

At multi-user boot /etc/rc.net brings the cards up, waits a few seconds
for their links, and asks DHCP for an address, a route and DNS on each
one that has a link. Behind the emulator's gateway the answer is always
the same:

| address | what |
|---|---|
| 10.0.2.15 | trinix |
| 10.0.2.2 | the gateway; it also stands for the host itself: a connection to it goes to the host's 127.0.0.1 |
| 10.0.2.3 | DNS: queries go to the host's resolver |
| 127.0.0.1 | trinix's own loopback |

On a TAP device or a board the address comes from whatever DHCP server
is on that network. `dhclient eth0` asks again, `dhclient -r eth0`
gives the lease back (dhclient(8)). A static address instead goes in
/etc/rc.conf (rc.conf(5)):

    ifconfig_eth0="inet 192.168.1.50 netmask 255.255.255.0"
    defaultrouter="192.168.1.1"

`ifconfig_eth1="NO"` leaves a card unconfigured, `ifconfig_eth0="DHCP"`
asks DHCP even without a link at boot. The name servers are in
/etc/resolv.conf.

## Using it

    ping example.com
    wget https://example.com/            # HTTP and HTTPS (TLS 1.3); -O FILE saves elsewhere
    nc example.com 80                    # a raw TCP connection; nc -l 7777 listens
    ssh alice@example.com                # the ssh client (dropbear's dbclient)
    scp file alice@example.com:          # copies over ssh
    netstat                              # the sockets; netstat -s the protocols' counters
    route                                # the routing table

wget checks HTTPS certificates against /etc/ssl/certs (Mozilla's
roots); `wget -k` skips the check. A file of trytes that is not plain
bytes (a trinix program) is sent in the byte view: `tbytes`, `nc -T`,
and httpd and wget do it on their own (chapter 4).

## Reaching trinix from the host

Behind the gateway nothing reaches trinix unless a port is forwarded:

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

On a TAP device or a board trinix has an address of the network's own,
and its services are reached there directly. In the Proxmox VM every
TCP and UDP port of the VM goes to trinix.

## Several machines on one wire

Emulators started with the same `--link DIR` share one Ethernet
segment. From a source tree, where each machine has its own disk, a
trivm and a riscv64 trinix side by side:

    ./trinix.sh --link /tmp/hub                  # in one terminal
    ./trinix.sh --arch riscv64 --link /tmp/hub   # in another

(`trinix.sh` hands options it does not know to the emulator; two
guests of one machine need two disks, so start the second emulator
itself: `out/trivm -c 4 --link /tmp/hub -d other.img out/bios.trx`.)
Each gets a card for the hub, eth1 beside the gateway's eth0. A hub has
no DHCP server until one of the guests runs one (below); without it,
give each guest an address of its own:

    ifconfig eth1 10.9.0.1 netmask 255.255.255.0 up     # in the first
    ifconfig eth1 10.9.0.2 netmask 255.255.255.0 up     # in the second
    ping 10.9.0.1                                       # from the second

## trinix as a router

A machine with two cards forwards IPv4 between them, translates a LAN's
addresses to its own (NAT), sends ports of its outside address to
machines inside, gives the LAN addresses by DHCP and answers its DNS
queries. On a VisionFive 2 with the internet on eth0 and a LAN on eth1,
the whole router is these files:

/etc/rc.conf:

    ifconfig_eth1="inet 192.168.77.1 netmask 255.255.255.0 up"
    gateway_enable="YES"          # forwarding (sysctl net.inet4.ip.forwarding=1)
    pf_enable="YES"               # the packet filter and NAT, from /etc/pf.conf
    dhcpd_enable="YES"            # addresses for the LAN
    dhcpd_ifaces="eth1"
    dnsfwd_enable="YES"           # DNS for the LAN, to /etc/resolv.conf's servers

/etc/pf.conf:

    ext_if = "eth0"
    lan_if = "eth1"
    set skip on lo
    nat on $ext_if from 192.168.77.0/24 to any -> ($ext_if)
    # a port of the router to a machine inside: its sshd at the router's 2222
    rdr on $ext_if proto tcp from any to ($ext_if) port 2222 -> 192.168.77.100 port 22
    pass in all
    pass out all

/etc/dhcpd.conf:

    subnet 192.168.77.0 netmask 255.255.255.0 {
        range 192.168.77.100 192.168.77.199;
        default-lease-time 7200;
    }

eth0 still takes its own address by DHCP from the upstream network. The
machines on eth1 get 192.168.77.100 and up, the router (192.168.77.1)
as their gateway and DNS server, and reach the internet through it.
The same works in the emulator with eth1 on a `--link` hub.

The pieces, to look at a running router:

    sysctl net.inet4.ip.forwarding      # 1: forwarding on
    pfctl -s nat                        # the translation rules
    pfctl -s rules                      # the filter rules; -v with their counters
    pfctl -s state                      # the connections passing through, and their translations
    pfctl -s info                       # how long it has been on, states and counters
    cat /var/db/dhcpd.leases            # who has which address
    pfctl -f /etc/pf.conf               # load changed rules (the states stay)
    pfctl -d                            # the filter off; pfctl -e on again

Filter rules block as well as pass: the last matching rule decides,
unless an earlier one is `quick`. For example, to let only ssh and the
web server in from outside:

    block in on $ext_if all
    pass in on $ext_if proto tcp to ($ext_if) port { 22, 80 }

Static routes for networks behind other routers go in rc.conf too
(`static_routes="far"`, `route_far="-net 10.3.0.0/24 10.2.0.9"`); see
pf.conf(5), pfctl(8), dhcpd(8), dhcpd.conf(5), dnsfwd(8) and rc.conf(5),
and docs/NET.md for what the filter does and does not do.

## Watching the wire

The tcpdump package shows the packets of a card, as on any Unix:

    pkg install tcpdump
    tcpdump -i eth0 -n                    # everything on eth0
    tcpdump -i eth1 -n port 67 or port 68 # the LAN's DHCP
    tcpdump -i eth0 -w /tmp/eth0.pcap     # to a file for Wireshark

In the emulator the host can capture too, without touching trinix:
`TRIVM_NET_PCAP=FILE` writes card 0's frames to FILE and card k's to
FILE.k.

## Speed

The iperf3 package measures a link (`pkg install iperf3`; `iperf3 -s`
on one side, `iperf3 -c ADDRESS` on the other, `-R` for the other
direction). On a VisionFive 2 at 1 GHz, from a Linux machine on the
same gigabit switch, trinix takes about 570 Mbit/s and sends about
460. TCP there uses window scaling with 1 MiB of buffer per direction;
the packet filter costs some 13% when it is on. In the emulator the
host's speed and the gateway set the pace instead.

## Between programs on one machine

Unix-domain sockets (AF_UNIX) connect programs inside trinix by a name
in the file system; `ls -l` shows such a name with an `s`. They carry
any tryte, as a pipe does. C programs use them as on any Unix, Tryton
programs through `socket.AF_UNIX` (/usr/share/doc/examples/sockets.ty).

## Limits

IPv4 only (IPv6 is planned). The emulator's gateway does not relay
ICMP errors. IPv4 datagrams can be fragmented and reassembled up to
32 KiB, including the header. The packet filter has no tables, anchors
or TCP sequence tracking. See docs/NET.md for the buffer and queue
limits and for the kernel's side.
