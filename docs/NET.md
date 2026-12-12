# Networking

Both emulator machines have the emulator NIC (docs/ISA.md "Network
interface" and docs/ISA-RV64.md "Devices") and, behind it, a gateway
that gives the guest the host's network without root privileges, as
QEMU's user-mode networking (slirp) does. On x86-64 the NIC is a
legacy virtio-net PCI device (os/modules/arch/x86_64/tnic.c) behind
QEMU's own user networking, which answers at the same addresses.
The kernel side (modules, the stack, sockets) is in docs/OS.md.

## Addresses

| address | what |
|---|---|
| 10.0.2.15/24 | the guest (trinix); MAC 52:54:00:12:34:56 |
| 10.0.2.2 | the gateway; also stands for the host itself: connections to it go to the host's 127.0.0.1 |
| 10.0.2.3 | DNS: queries are forwarded to the host's resolver (the first IPv4 nameserver in /etc/resolv.conf; `TRIVM_DNS=ip:port` in the environment overrides it) |
| 52:55:0a:00:02:02 | the gateway's MAC (it answers ARP for .2 and .3) |

## What the gateway does

- **ARP.** It answers who-has 10.0.2.2 and 10.0.2.3, and learns the
  guest's MAC from its requests and frames.
- **ICMP echo.**
  - To 10.0.2.2 (and 10.0.2.3) it answers itself.
  - To other addresses it relays through the host's unprivileged ICMP
    datagram socket (SOCK_DGRAM, IPPROTO_ICMP) and passes the replies
    back.
- **UDP.** NAT: a host UDP socket per guest source port, which sends to
  the real destination and relays replies. The gateway raises the host
  socket's send buffer when needed to send a full-size reassembled
  datagram in one write. DNS to 10.0.2.3:53 goes to
  the host's resolver, and its replies come back from 10.0.2.3:53.
  Replies from the host's 127.0.0.1 come back from 10.0.2.2. A mapping
  unused for two minutes is dropped.
- **TCP.**
  - The gateway ends the guest's connection itself and opens a host TCP
    socket to the destination (10.0.2.2 means 127.0.0.1). The host
    kernel negotiates TCP options on that separate connection.
  - It answers SYN with SYN-ACK once the host connect succeeds, or RST
    if it fails.
  - The guest-facing connection uses a 1460-byte MSS and negotiates
    TCP window scaling. Its send and receive buffers are 128 KiB each.
    Unacknowledged segments are retransmitted after 200 ms.
- **Port forwards.**
  - `trivm -N hostport:guestport` (repeatable) listens on 127.0.0.1:hostport.
    Hostport 0 takes a free port; once all forwards listen, the
    emulator writes them, a `HOST GUEST` line each, to the file named by
    `$TRIVM_FORWARDS`. The tests use it: a port picked in advance could
    be taken by the time the emulator binds it.
  - Each accepted connection becomes a TCP connection from the gateway
    to 10.0.2.15:guestport. ssh into trinix works this way
    (`./trinix.sh -N 2222:22`, ports/dropbear/TRINIX.md).
- **No NIC.** Without `-n`, `-N`, `--tap` or `--link`, NET_STAT reads 0.
- **Checksums.** The gateway checks the IPv4 header checksum and the
  ICMP, UDP (unless 0) and TCP checksums of what the guest sends, and
  drops what does not add up. What it sends carries correct ones.

## Several cards

A machine has up to four cards (docs/ISA.md "Network interface"). Card
0 is the gateway's when `-n` or `-N` is given (or the TAP device's with
`--tap IF`, Linux only); each `--link DIR` adds a card on the hub DIR:

- The hub is a directory. Each card on it binds a Unix datagram socket
  DIR/PID-CARD there and sends every frame to all the other sockets in
  the directory (read again at most once a second, and at once after a
  send to a socket that is gone). Emulators started with the same DIR
  share one Ethernet segment: no gateway, no DHCP, no addresses but
  the ones the guests set (`ifconfig eth1 10.9.0.1 netmask
  255.255.255.0`).
- A link card's MAC is 52:55, the emulator's process ID and the card
  number, so the guests on one hub never share one.
- A frame the receiving emulator cannot take at once (its socket's
  buffer full) is dropped, as on a busy wire.
- POSIX hosts only; the path must fit a socket address (about 100
  bytes). The hub can mix the two machines: a trivm and a riscv64
  guest on one DIR talk to each other.

The kernel names the cards eth0, eth1, ... in card order (tnic).
`TRIVM_NET_PCAP=FILE` captures card 0 into FILE and card k into FILE.k.

### A guest as a router

A guest with cards on two hubs can forward IPv4 between them. Give each
interface an address, add the static routes of the neighboring machines,
and turn forwarding on:

    ifconfig eth0 10.1.0.1 netmask 255.255.255.0 up
    ifconfig eth1 10.2.0.1 netmask 255.255.255.0 up
    sysctl net.inet4.ip.forwarding=1

`net.inet4.ip.forwarding` is 0 by default. With it on, inet4 checks the
header checksum and length of a packet not addressed to the guest, drops
multicast, broadcast and unroutable sources (0.0.0.0, 127/8 and
broadcast), decrements the TTL and sends the packet out the interface
its route selects. A TTL of 1 or less brings ICMP time exceeded to the
source; no route brings net unreachable; a datagram too large for the
outgoing MTU is fragmented unless DF is set, in which case the source
gets fragmentation-needed with the next-hop MTU. ARP resolution queues
the packet as for a local send. ICMP errors are never sent about ICMP
errors, broadcasts or non-first fragments.

A packet may leave by the interface it arrived on. inet4 forwards it and
sends no ICMP redirect. The counters are in `netstat -s` as packets
forwarded, dropped for no route and dropped for TTL exceeded.

For example, with the router above at 10.1.0.1 and 10.2.0.1, a guest on
the first hub reaches the second either by a default route or by a
network route:

    ifconfig eth0 10.1.0.2 netmask 255.255.255.0 up
    route add default 10.1.0.1
    # or: route add -net 10.2.0.0/24 10.1.0.1

The same at boot, from /etc/rc.conf (rc.conf(5); /etc/defaults/rc.net
adds the routes after the interfaces have their addresses):

    ifconfig_eth0="inet 10.1.0.1 netmask 255.255.255.0"
    ifconfig_eth1="inet 10.2.0.1 netmask 255.255.255.0"
    gateway_enable="YES"
    static_routes="far"
    route_far="-net 10.3.0.0/24 10.2.0.9"

Forwarding is one switch for the machine, as on the BSDs: to keep an
interface out of it, block its traffic with the packet filter.

### Packet filter and NAT

inet4 has a packet filter in the manner of OpenBSD's pf (before 4.7),
os/modules/inet4/pf.h, loaded and shown by pfctl(8) from pf.conf(5),
started at boot by the `pf` service. It sees each IPv4 packet that
arrives on an interface (in ip_rx, before the packet is delivered or
forwarded) and each that leaves (ip_send_on for the machine's own,
ip_forward for the forwarded), except on lo and `set skip` interfaces.
Fragments are reassembled before it sees them, so ports are always
there; a forwarded datagram that is too big for the next link is
fragmented again on the way out.

For a packet: a state that matches passes it; otherwise, leaving, the
first nat rule that matches translates its source, arriving, the first
rdr rule its destination; then the filter rules decide on the packet as
translated, the last matching rule or the first matching `quick` one,
and with no match it passes. A pass rule (unless `no state`) and every
translation make a state, so the rest of the connection, both ways, is
not filtered again.

A state holds three endpoints: lan (inside), gwy (what the outside sees:
lan's translation, or the address a redirect came to; lan itself
without translation) and ext (outside). A state is bound to the
direction it was made in, as pf's: a packet going the way the first one
went matches it in that direction only, an answer in the other. A
forwarded connection therefore has two states, one where it came in and
one where it left, and translation happens on its state's interface
only. ICMP errors quote the header of the packet they are about; when
that packet belongs to a state the error passes, and on a NAT's
interface the error's address, the quoted header and the checksums are
translated with it, so `ping -t` and port unreachable work through NAT.

Source NAT gives TCP and UDP a port from 50001-65535 and ICMP echo a new
identifier, so a LAN shares one address. A redirect (rdr) sends a port
of the router to an inside host. Checksums are updated incrementally
(RFC 1624); a UDP datagram without a checksum keeps none. States expire
as pf's do (TCP 30 s opening, 24 h established, 60 s closing, 10 s after
a RST; UDP 30 s until answered, then 60 s; ICMP 20 s), in a table of
2,048 entries searched by hash; a full table blocks the connection that
needs one more. Rules: 256 in a set; a load fills the inactive set and
one ioctl makes it active, so a failed load changes nothing and states
outlive a reload.

Not there: TCP sequence tracking (pf's window check), tables, anchors,
`self`, binat, route-to, pflog (`log` only counts), IPv6.

## Limits

- The guest-facing IPv4 link has a 1500-byte MTU. The gateway
  reassembles guest datagrams of up to 32 KiB and fragments UDP and
  ICMP messages that exceed the MTU on the way back. It uses the same
  four-slot, 30-second reassembly limit as inet4.
- No ICMP errors are relayed (no "port unreachable" for UDP, no
  "time exceeded"); a refused TCP connect becomes an RST.
- TCP omits SACK and timestamps. Retransmissions back off from
  200 ms to 1.6 s; after 15 unanswered ones the connection is reset.
  At most 256 TCP connections and 64 UDP/ICMP mappings.
- The subnet holds only 10.0.2.2 and 10.0.2.3: packets to other 10.0.2.x
  addresses, broadcast and multicast are dropped, except broadcast DHCP
  to the emulator's own server.

A transfer that stalls: `kill -USR1` to the emulator writes the
gateway's state to `$TMPDIR/trivm-PID-net.txt` (nic.c, tcp.c
`tcp_dump`): the frames queued for the guest, and for each TCP
connection its state, `slen` (bytes from the host the guest has not
acknowledged; at 128 KiB the gateway stops reading the host), the
guest's window `wnd`, `una`/`nxt`/`max` from the initial sequence
number, the retransmissions `tries` and the ms to the timer.

## The kernel side

The network has three layers. On both machines, the driver and IPv4
load as modules (docs/OS.md "Modules").

| layer | where | what |
|---|---|---|
| core | os/kernel/net.c, netdev.c, netio.c, netlock.c, net.h | network devices, lo, ethertype dispatch, the socket layer, socketcall, the bpf tap |
| driver | os/modules/tnic.h, machine adapters in arch/ | the NIC above: eth0, IRQ 4 |
| family | os/modules/inet4.c, inet4/*.h | ARP, IPv4, ICMP, UDP, TCP, AF_INET sockets |

The core knows no protocol, so IPv6 can be a second family module
(inet6.ko) next to inet4 without changing it.

- **Lock order** (docs/OS.md, "SMP"). The BKL comes first if
  needed, then the hart's configuration reader slot, one socket,
  one transport index stripe, pf state shards in ascending order,
  one ARP cache, one ring, one capture descriptor and finally a
  leaf lock (frames or random). Omit unneeded locks. Readers on
  different harts use different slots. Writers hold the BKL and
  take every slot for module changes, configuration and snapshots
  such as netstat. AF_UNIX uses the BKL alone.
  - Each device has a receive and a transmit lock for its queue
    pair. Drivers drop the receive lock while inet4 owns a buffer
    and return it to DMA afterwards. A hart never holds two ring
    locks. The GMAC takes its transmit lock for reaping and sending.
    TCP builds hardware packets in hart-local memory so no transmit
    descriptor is held through filtering or ARP. A TCP data segment
    on lo still goes directly into the reserved transmit slot.
  - Internet sockets own their queues. TCP uses 128 stripes for
    1024 buckets, including listeners. A lookup saves a stable slot
    number under the stripe, then takes the owner's lock and checks
    the match again. A listener owns its children until accept,
    and an orphan has a lock in the slot itself. Each tick locks
    one connection at a time. Delayed ACKs use a list of slot
    numbers per hart, with immediate ACKs when full. UDP uses
    local-port buckets, raw sockets use protocol buckets. Delivery
    checks the binding generation after locking the socket.
  - Each interface has its own neighbours and pending ARP queue.
    Fragments share a reassembly table. A hart copies a completed
    packet out before releasing the slot. Filter rules, routes and
    addresses stay fixed while a reader runs. A state belongs to
    the shard of its external address. Lookup checks both endpoint
    shards and NAT port selection also checks the gateway's shard.
    A block return goes out after releasing the shards.
- **Notifications.** Under the socket or capture descriptor lock,
  a producer links the channel into its hart's pending list once.
  The link is permanent even across close and reuse of the table
  entry. The BKL holder detaches lists on entry and after network
  work, clears each link and calls wakeup, including poll and
  kqueue. Readiness probes keep the BKL through publication of
  the wait and never drain notifications themselves. An Internet
  data call compares the socket event number after reacquiring
  the BKL and retries if a wakeup raced its EAGAIN.
- **SMP data path.** IRQ_NET releases the BKL after selecting and
  pinning the handler. The receiving hart runs the driver, filter,
  forwarding, transport input and delayed ACKs. Internet read,
  write, sendto and recvfrom pin user pages under the BKL and
  release it before taking the socket lock. Transfer and loopback
  delivery finish before the BKL is reacquired. A busy count delays
  final close. Accept, connect, close, poll and kevent use the BKL.
- **Devices.** A driver fills a `struct netdev` (name, MAC, MTU, xmit)
  and calls `netdev_register`, which gives it an ifindex. Each received
  frame goes to `net_rx`, which taps it for packet capture and hands it
  to whoever registered its ethertype (`net_register_proto`). `net_xmit`
  taps a frame after a successful transmit. `/dev/bpf` (bpf(4)) gives
  each open its own buffers and classic BPF filter. Promiscuous mode is
  a count on the network device; tnic only records it (the emulator NIC
  already receives every frame), while the VisionFive 2 GMAC sets its
  receive-all bit. Loopback is captured in both directions because it is
  sent through `net_xmit` and delivered through `net_rx` like any other
  device.
- **Families** register their socket operations (`struct sockops`) for
  a family number (`net_register_family`). The core keeps the file
  (FD_SOCKET), copies data in and out, and does the waiting:
  - an operation that cannot finish yet returns -EAGAIN;
  - the core sleeps on the socket, and the TRAP runs again when the
    family calls `sock_wakeup`;
  - poll() asks the family's poll operation.
  - SO_RCVTIMEO/SO_SNDTIMEO and nonblocking sockets (SOCK_NONBLOCK in
    the type, or FIONBIO) are handled in the core.
- **The timer.** Hart 0 checks links under the BKL every 10 ms,
  then releases it for driver polling and each family's tick.
  The interrupt and poll paths reap transmit completions under
  the transmit lock. TCP publishes a deadline per slot for
  retransmit, blocked output, keepalive and closing states. The
  tick locks only due connections and checks their timers again.
- **lo, the loopback device,** is part of the core (ifindex 1, from
  boot), so every family uses the same one (inet4 for 127/8, one day
  inet6 for ::1). A frame sent on lo is queued and comes back in
  through net_rx at the end of the socket call that sent it, or on the
  timer: never inside the protocol code that sent it, and a ping to
  127.0.0.1 takes well under a millisecond. It has counters and can be
  taken down (`ifconfig lo down`) like any device. After lo, the core
  also calls each family's flush operation, if it has one. On riscv64
  and x86-64 lo's MTU is 32 KiB (net.h NET_MAXFRAME), so a TCP segment
  over it carries up to 32 KiB less headers. TCP moves up to
  32 pages (128 KiB) at once between a ring and pinned user pages
  on those machines. On trivm a stream transfer stages one page
  at a time to convert between bytes and trytes.
- **Bytes in the kernel** are `u8` (net.h: `unsigned char`): frames,
  socket data, packet building and checksums in the core, the drivers
  and inet4. On trivm a `u8` is a tryte holding 0..255; socket
  addresses stay `char`.
- **Unloading.** `rmmod inet4` is refused (-EBUSY) while any socket or
  TCP connection exists; `rmmod tnic` disarms the receive buffer first.
- **Sockets** live in a table that grows in chunks of frames
  (os/kernel/ktab.c): no fixed count; each one holds an open file, so
  kernel.maxfiles and the process's RLIMIT_NOFILE bound them
  (docs/OS.md "Limits").
- **The listen backlog** is capped by `net.core.somaxconn` (default 512,
  range 1..65535): listen() takes min(backlog, somaxconn), and a
  backlog below 1 is 1. A SYN that finds the backlog full is dropped
  and the peer sends it again.

### Sockets from user space

`<sys/socket.h>`, `<netinet/in.h>`, `<arpa/inet.h>`, `<netdb.h>`,
`<net/if.h>`; libc os/lib/socket.c. Every call is socketcall (TRAP 64).

- **Data is bytes,** one byte (0..255) per char, as `tfs putb` and the
  NIC have them. A char outside 0..255 is sent mod 256. Unix-domain
  sockets (below) carry any char.
- **Files of trytes** (programs, objects) cross the network in the byte
  view of <tbytes.h>, which takes any tryte (gzip and bzip2 use it
  too):
  - `tbytes` encodes and `tbytes -d` decodes, as a filter:
    `tbytes < /bin/sh | nc host 7777`;
  - `nc -T` does it both ways (both ends need -T); with -u each
    datagram holds up to 368 trytes (1472 bytes encoded) and is decoded
    on its own;
  - httpd sends a file with trytes outside 0..255 in the byte view,
    marked `Content-Encoding: x-tbytes`, and wget decodes it, so
    `wget http://trinix/bin/sh` gets the program as it was;
  - a .tgz is bytes already.
- **Addresses are numbers.** `sockaddr_in` has the native layout of
  `int` family, `int` port and `long` address: three words on trivm,
  16 bytes on RV64. The address a.b.c.d is a·2²⁴ + b·2¹⁶ + c·2⁸ + d. Host and
  network order are the same, so htons/htonl/ntohs/ntohl do nothing.
- **Names** resolve through /etc/hosts, then the names the resolver
  answers itself (the machine's own name is 127.0.0.1; `gateway` and
  `host` are the default route's gateway, hosts(5)), then DNS (A
  records over UDP) to the nameservers in /etc/resolv.conf: 10.0.2.3
  behind the emulator's gateway, else what DHCP gave.
- **DHCP sockets.** The root-only `SIOCDHCP` ioctl on an unbound
  IPv4 UDP socket takes an ifreq with the interface name. It binds
  client port 68 on that interface, including while it has no address.
  It sends to UDP port 67 and accepts replies from that server port.
- **Ping sockets.** `socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP)` works for
  anyone: the program sends an ICMP message, the kernel adds the IP
  header, and replies come back as whole IP packets. SOCK_RAW is the
  same for root, for any protocol.

### inet4.ko

- **Addresses and routes.** One address and netmask per device
  (`ifconfig eth0 10.0.2.15 netmask 255.255.255.0`), the connected
  subnets they imply, and up to 16 static routes (`route add default
  10.0.2.2`, `route add -net 10.2.0.0/24 10.1.0.1`). The longest
  matching prefix wins; a connected subnet wins a tie. Packets to 127/8
  and to our own addresses go out on lo, without ARP; inet4 gives lo
  127.0.0.1/8 when it loads.
- **ARP.** A 16-entry cache and up to four datagrams awaiting address
  resolution, one per next hop and interface. The datagram is kept
  whole until ARP resolves its destination. Pending entries expire
  after 30 seconds.
- **IPv4 fragmentation.** IP datagrams, including their headers, are
  capped at 32 KiB. UDP, raw and ICMP transmit across the interface MTU
  using RFC 791 fragment offsets and one identification per datagram.
  TCP uses MSS-sized segments with DF set; the MSS it offers and
  accepts is the MTU of the interface the route leaves by, less 40
  (1460 on Ethernet, 16344 over lo on a byte machine). There is no path
  MTU discovery. inet4 reassembles up to four datagrams at a time, keyed by
  interface, source and destination, protocol and identification.
  Four fixed slots use about 144 KiB. Incomplete datagrams expire
  30 seconds after their first fragment, even if more fragments arrive.
  Identical overlapping bytes are accepted. Conflicting bytes or
  contradictory final lengths discard the whole datagram and block its
  key until expiry. IP options are ignored. ICMP answers echo requests
  and sends port unreachable for UDP. With `net.inet4.ip.forwarding` on,
  packets for other machines are forwarded as "A guest as a router"
  describes. Raw sockets see the reassembled
  IPv4 packet, including its header.
  [RFC 791](https://www.rfc-editor.org/rfc/rfc791.html)
- **UDP.** 16 datagram and raw sockets in total, each queueing up to six
  datagrams. A UDP payload can be up to 32,740 bytes and a raw send up
  to 32,748 bytes. Large queued messages share a 512 KiB frame budget;
  a packet that would exceed a queue or budget is dropped.
- **TCP.** Up to `net.inet4.tcp.max_conns` connections. On
  riscv64 and x86-64 the default is 8192 and the ceiling is 65536.
  On trivm the default is 1024 and the ceiling is 2187. Listeners,
  TIME_WAIT and connections awaiting accept count too.
  `net.inet4.tcp.conns` is how many there are now. Beyond
  max_conns, `socket()` fails with ENOBUFS and a SYN to a listener is
  dropped. Lowering the limit below what is in use refuses new ones.
  - Each unscaled direction has an 8 KiB window. The first 512 bytes
    fit inside the control block. A write beyond that prefix takes
    frames for the full ring, released when the ring drains and no
    out-of-order data remains. The first 16 base blocks are kept for
    reuse. The rest go back when the connection ends. The kernel
    owns the sysctls, so they persist across inet4.ko reloads.
  - inet4 offers RFC 7323 Window Scale when it can reserve larger rings
    in each direction: on trivm shift 1 and 128 KiB rings (up to
    131,070 bytes advertised), at most 64 connections, about 16 MiB;
    on riscv64 and x86-64 shift 5 and 1 MiB rings, at most 16
    connections, about 32 MiB (tcp_table.h; at 128 KiB the VisionFive 2
    over a 5 ms Wi-Fi path topped out at 200 Mb/s). A connection to
    one of the machine's own addresses (lo) takes 256 KiB rings
    instead: no round trip to cover, and its copies stay in the
    VisionFive 2's 2 MiB L2 (loopback 2.06 -> 2.58 Gb/s). SYN windows are
    unscaled. Once both sides offer the option, inet4 uses the peer's
    shift for the send window. A missing peer option releases the
    larger rings and keeps the 8 KiB buffers. Connections fall back to
    the base buffers if the budget or memory runs out. This fixed
    budget needs no buffer-size sysctl.
  - Timestamps are optional in RFC 7323 and are deferred. The intended
    rates and receive windows do not require PAWS to distinguish old
    data after a sequence wrap on these links. For example, at a 100 ms
    round trip a full 128 KiB flight wraps 32-bit sequence space in
    about 55 minutes (a 1 MiB flight in about 7). There is no SACK or
    congestion control.
    [RFC 7323](https://www.rfc-editor.org/rfc/rfc7323.html)
  - A segment that arrives after a hole is written into the receive
    ring where it belongs and its range noted (up to 8 ranges); the
    hole is acknowledged at once, and when it fills the connection's
    rcv_nxt moves over everything that joins it. A FIN after a hole is
    noted and taken when the hole fills. In-order data is acknowledged every
    second segment and at the end of each batch of frames a driver hands
    over (net_rx_done; for a polled driver on the timer), so a held-back
    ACK never waits for a timer; a duplicate, a segment after a hole,
    one that fills it and a FIN are acknowledged at once (one ACK per
    segment cost 16% of the board's receiving hart). Three duplicate
    acknowledgements (RFC 5681: no data, nothing new acknowledged, the
    same window, data outstanding) send the oldest unacknowledged
    segment again at once (fast retransmit). A segment the device
    refuses (its transmit queue full: -ENOBUFS) is not counted as sent;
    TCP sends it on the next ACK or tick. One too big for the route's
    MTU now (-EMSGSIZE) lowers the MSS to it. Before,
    out-of-order segments were dropped: four parallel streams from a
    10 GbE host collapsed to 5 Mb/s on the VisionFive 2 (now 317).
  - A retransmission timeout (300 ms, doubling to 6 s) goes back to the
    oldest unacknowledged byte; after 12 the connection is dropped. A
    zero window is probed with one byte.
  - TIME_WAIT lasts 2 s, longer while the socket still has data to
    read. A RST in TIME_WAIT is ignored (RFC 1337); one in LAST_ACK or
    CLOSING lets the socket read what it has, then end of file. After
    the peer's FIN no window update is sent: the peer may be gone, and
    its RST used to throw away the data not yet read. Closing with
    unread data sends RST.
- **Tables.** The TCP directory has one stable slot per possible
  endpoint with an owner, orphan lock, deadline and control block
  pointer. The connection index has 1024 buckets by local and remote
  port. Local port reservations have separate chains using the
  listener stripes. The receive path
  matches the addresses and ports in a bucket, then checks for a
  listener on a miss. Only endpoints with pending work take part in
  the batch of delayed ACKs; wakeups go out at once, each socket's
  wait link merging the repeats until the BKL holder drains them. The directory, UDP table, datagram
  staging buffers and reassembly slots live in frames allocated by
  mod_init. Module unload gives them back with the cached TCP blocks
  and any pending ARP datagrams.

### Unix-domain sockets (AF_UNIX)  (2026-11-28)

Local sockets between processes, named by a path in the file system,
as in BSD. They are part of the kernel image, not a module: local IPC
needs no network, and services rely on it being there.

- **Where.** os/kernel/usock.c, a family like inet4 (`struct sockops`,
  registered at boot for AF_UNIX = 1); the core does the files, the
  waiting, poll(), nonblocking sockets and timeouts as for any family.
- **Data is trytes,** as in a pipe, not bytes as on the network: a
  unix socket carries any tryte unchanged, so text in code points and
  files of trytes pass without the byte view. The core's mod-256 step
  is for the families that speak bytes (inet4); a family says which it
  is in its sockops.
- **Types.** SOCK_STREAM and SOCK_DGRAM, both reliable and in order.
  SOCK_SEQPACKET is not in v1.
- **Names.** `struct sockaddr_un { sun_family; char sun_path[108]; }`.
  - bind() makes a socket node at the path: a new inode type, T_SOCK
    (6) in tfs, with no data blocks, owned by the caller, mode 0777
    less the umask (as BSD). The path existing already is EADDRINUSE.
  - connect() (and sendto() of a datagram) needs search permission on
    the directories and write permission on the node, as on Linux and
    BSD. The bound socket keeps its node referenced, and the kernel
    finds it by that in-core inode, so a node unlinked and made again
    at the same path is a new name. A node that no socket holds (its
    server exited) is ECONNREFUSED, and so is a stream connect() when
    the listener's backlog is full (as BSD; the client tries again);
    the wrong type at the name is EPROTOTYPE.
  - A connect() completes at once: the new connection waits in the
    listener's queue, and what the client writes is kept for the
    accepted socket. Closing the listener ends the queued ones (the
    clients read end of file).
  - Closing the socket leaves the node; unlink() removes it, as on
    every Unix (servers unlink before bind). After a reboot old nodes
    are only names.
  - Unnamed sockets (socketpair, a client that did not bind) have an
    empty address. No abstract names (Linux's leading NUL).
- **socketpair(AF_UNIX, type, 0, sv):** two connected sockets, either
  type; socketcall 8, as on Linux/i386.
- **Buffers.** Each socket receives into `net.unix.bufsize` trytes
  (sysctl; default 19683, 2187..1594323), frames taken when it is
  first needed (at connect() for a stream) and given back at close. A
  stream writer waits while the peer's buffer is full. A datagram is
  at most a page (2187 trytes on trivm, 4096 bytes on riscv64: what
  the core copies in one call) and is queued whole, 64 at most; to a
  full receiver the sender waits if the two are a connected pair
  (socketpair, or each connect()ed to the other) and gets ENOBUFS
  otherwise, as on BSD (whom to wake is only known for a pair).
- **Ends.** When the peer closes, a read gives 0 (end of file) once the
  data is read, and a write fails with EPIPE and SIGPIPE, as in a pipe.
  shutdown() works per direction.
- **Credentials.** The peer's pid, uid and gid as they were at
  connect() or socketpair(): `getsockopt(SOL_SOCKET, SO_PEERCRED)` and
  libc's `getpeereid()`, so a server can tell who called (socketcall
  15, getsockopt, comes with it).
- **Tools and checks.** `ls -l` shows `s`; `tfs ls` shows type 6, and
  fsck (the host's and /sbin/fsck) takes T_SOCK nodes (no blocks).
  netstat does not list unix sockets yet.
- **Tests.** os/tests/usocktest.c in the os suite: data and trytes,
  end of file and EPIPE, names, credentials, each wakeup, a full
  buffer, the backlog, datagrams, permissions, no frames lost, and a
  node across a reboot. It passes on riscv64 too.
- **Tryton.** `socket.AF_UNIX`, `socket.socketpair()`, bind/connect
  with a str path; data stays bytes, as in CPython (docs/TRYTON-NET.md
  "Unix-domain sockets", tests/ty/usock.ty against the host's python3).
- **Not in v1:** passing descriptors (SCM_RIGHTS: sendmsg/recvmsg with
  control messages), SOCK_SEQPACKET, abstract names.

### Boot and tools

init runs /etc/rc.net at the start of multi-user boot. This hook
sources /etc/defaults/rc.net, which loads inet4, then tnic on the two
emulator machines or gmac when the JH7110 tree describes the selected
Ethernet port. Without `gmac=`, the first supported enabled port
is selected. The board's driver handles RX and TX completion through
the PLIC on each port's assigned hart. Without a MAC interrupt in
the tree it services the rings from the timer. Hart 0 periodically
checks PHY link state. Frames heard while the interface is down, unsupported
ethertypes and DMA metadata are excluded from the receive drop count.

The startup script reads /etc/rc.conf. An explicit `ifconfig_eth0="DHCP"`
selects dhclient even with a firmware address. Otherwise a matching
`ip=CLIENT::GATEWAY:MASK::eth0:off` boot argument takes precedence.
Add `dns=ADDRESS` to write a resolver from the firmware. Without a
matching boot argument, a static `ifconfig_eth0="inet ADDRESS netmask MASK up"`
uses ifconfig and the optional `defaultrouter="GATEWAY"` setting.
`NO` leaves an interface unconfigured. An unset interface policy
defaults to DHCP. See [VisionFive 2 boot examples](BOARDS.md#ethernet).

dhclient obtains a lease with bounded retries, sets the address and
mask, installs the first router and writes up to three DNS servers
to /etc/resolv.conf. It then renews at T1, tries any server at T2 and
clears the lease on expiration or NAK. Use `dhclient -r eth0` to send
DHCPRELEASE and clear the leased configuration. Lease events go to
syslog. The IPv4 stack has one system-wide default route and resolver.
The emulator gives out 10.0.2.15/24 with router 10.0.2.2 and DNS
10.0.2.3 on both machines, without host sockets. `TRIVM_DHCP_LEASE`
sets the emulator's lease duration in seconds (4 through 86400,
default 3600), or 0 to disable DHCP for tests.

The servers, httpd on
port 80 and dropbear (ssh) on port 22, are services, off until
/etc/rc.conf enables them (docs/OS.md "Services": `service httpd
enable`, `service dropbear enable`). Dropbear and dbclient support
the hybrid SSH key exchanges `mlkem768x25519-sha256` (preferred)
and `sntrup761x25519-sha512` on both machines. Dropbear serves SFTP
through /usr/libexec/sftp-server, including transfers from OpenSSH scp
clients that use SFTP by default. The trinix scp client uses the original
SCP protocol. On trivm, both protocols send one octet per tryte, taking
the low eight bits. Use tbytes(1) for lossless copies of arbitrary trytes.

| tool | what |
|---|---|
| dhclient [-r] IFACE | acquire, maintain or release an IPv4 lease |
| ifconfig [IFACE [ADDR] [netmask M] [up\|down]] | devices, addresses, counters |
| route [add default GW \| add -net NET/PFX GW \| del ...] | IPv4 routes |
| netstat [-s] | TCP and UDP sockets; -s: IPv4 forwarding counters |
| ntpdate [-q] SERVER ... | Query IPv4 SNTP over UDP port 123 and optionally set realtime |
| ping [-c N] [-i MS] [-t TTL] HOST | ICMP echo |
| nc [-u] [-T] HOST PORT, nc -l [-u] [-T] PORT | netcat, TCP or UDP; -T for files of trytes |
| tbytes [-d] [FILE] | trytes to bytes and back (the byte view) |
| wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL | HTTP/1.0 GET of http:// and https:// (TLS 1.3, the certificate checked against /etc/ssl/certs; -k skips the check), redirects followed; --tbytes: the body is the byte view of trytes (<tbytes.h>); ports/tls/wget.c |
| httpd [-p PORT] [-d DIR] [-u USER] | a small file server with nonblocking HTTP and FastCGI connections; -u: bind, then run as USER (the service: httpd) |

## Tests

`rv64netlock` first checks notification races on the host. With QEMU
it boots four riscv64 harts with a test module for two virtio-mmio
ports. Three rounds each run twelve TCP streams and two UDP clients,
alternating blocking I/O, poll and kevent. The guest compares each
echoed file with cmp. The suite checks the interrupt counts on harts
1 and 2 and reports overlapping entries into input. To measure iperf3
and HTTP on the same topology, run
`NETLOCK_BENCH=1 sh tests/rv64/netlock/run.sh` with iperf3 on the host.

The `dhcp` and `rv64dhcp` suites exercise the emulator lease, renewal,
rebinding, release, timeout and both boot configuration paths without
host sockets. The `rv64gmac` register model exercises DMA interrupt
acknowledgement, receive bursts and transmit completion.

`forward` and `rv64forward` run three guests on two hubs with one of
them routing: pings and a TCP transfer through it, time exceeded and
net unreachable from it, the route table's connected, default, network
and deleted routes, the counters, and nothing through it with forwarding
off. `pf` and `rv64pf` set a NAT router up from rc.conf and pf.conf at
boot and pass TCP, UDP, echo and ICMP errors through its NAT, a redirect
in, and refuse what its rules block (tests/pf/run.sh); before them, the
host test tests/pf/host.c runs inet4's own code against crafted packets
and checks every translated packet's checksums, the rule order, state
expiry, fragments and the state limit. tests/forward/host.c does the same
for forwarding.

The `inet` and `rv64inet` suites cover loopback TCP and UDP, ICMP,
HTTP in both directions and the emulator's TCP port forwarding.
`ssh` and `rv64ssh` exercise the same dropbear sessions and file
transfers on both machines. The `net` suite exercises the ternary
NIC from a bare program.
