# Networking

Both machines have the emulator NIC (docs/ISA.md "Network interface"
and docs/ISA-RV64.md "Devices") and, behind
it, a gateway that gives the guest the host's network without root
privileges, as QEMU's user-mode networking (slirp) does. The kernel
side (modules, the stack, sockets) is in docs/OS.md.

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
- **No NIC.** Without `-n` or `-N`, NET_STAT reads 0.
- **Checksums.** The gateway checks the IPv4 header checksum and the
  ICMP, UDP (unless 0) and TCP checksums of what the guest sends, and
  drops what does not add up. What it sends carries correct ones.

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
| core | os/kernel/net.c, net.h | network devices, lo, ethertype dispatch, the socket layer, socketcall, the bpf tap |
| driver | os/modules/tnic.h, machine adapters in arch/ | the NIC above: eth0, IRQ 4 |
| family | os/modules/inet4.c, inet4/*.h | ARP, IPv4, ICMP, UDP, TCP, AF_INET sockets |

The core knows no protocol, so IPv6 can be a second family module
(inet6.ko) next to inet4 without changing it.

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
- **The timer.** Hart 0 calls every family's tick each 10 ms: TCP
  retransmissions, TIME_WAIT.
- **lo, the loopback device,** is part of the core (ifindex 1, from
  boot), so every family uses the same one (inet4 for 127/8, one day
  inet6 for ::1). A frame sent on lo is queued and comes back in
  through net_rx at the end of the socket call that sent it, or on the
  timer: never inside the protocol code that sent it, and a ping to
  127.0.0.1 takes well under a millisecond. It has counters and can be
  taken down (`ifconfig lo down`) like any device. After lo, the core
  also calls each family's flush operation, if it has one.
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
- **The listen backlog** is capped by `net.core.somaxconn` (default 128,
  as on Linux; 1..65535): listen() takes min(backlog, somaxconn), and a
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
- **Names** resolve through /etc/hosts, then DNS (A records over UDP)
  to the nameservers in /etc/resolv.conf: 10.0.2.3, the gateway.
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
  (`ifconfig eth0 10.0.2.15 netmask 255.255.255.0`) and one default
  gateway (`route add default 10.0.2.2`). Packets to 127/8 and to our
  own addresses go out on lo, without ARP; inet4 gives lo 127.0.0.1/8
  when it loads.
- **ARP.** A 16-entry cache and up to four datagrams awaiting address
  resolution, one per next hop and interface. The datagram is kept
  whole until ARP resolves its destination. Pending entries expire
  after 30 seconds.
- **IPv4 fragmentation.** IP datagrams, including their headers, are
  capped at 32 KiB. UDP, raw and ICMP transmit across the interface MTU
  using RFC 791 fragment offsets and one identification per datagram.
  TCP uses MSS-sized segments with DF set. There is no path MTU
  discovery. inet4 reassembles up to four datagrams at a time, keyed by
  interface, source and destination, protocol and identification.
  Four fixed slots use about 144 KiB. Incomplete datagrams expire
  30 seconds after their first fragment, even if more fragments arrive.
  Identical overlapping bytes are accepted. Conflicting bytes or
  contradictory final lengths discard the whole datagram and block its
  key until expiry. IP options are ignored. ICMP answers echo requests
  and sends port unreachable for UDP. Raw sockets see the reassembled
  IPv4 packet, including its header.
  [RFC 791](https://www.rfc-editor.org/rfc/rfc791.html)
- **UDP.** 16 datagram and raw sockets in total, each queueing up to six
  datagrams. A UDP payload can be up to 32,740 bytes and a raw send up
  to 32,748 bytes. Large queued messages share a 512 KiB frame budget;
  a packet that would exceed a queue or budget is dropped.
- **TCP.** Up to `net.inet4.tcp.max_conns` connections (default 256,
  at most 2187). Listeners, TIME_WAIT and connections not yet accepted
  count too; `net.inet4.tcp.conns` is how many there are now. Beyond
  max_conns, `socket()` fails with ENOBUFS and a SYN to a listener is
  dropped. Lowering the limit below what is in use refuses new ones.
  - Each connection starts with 8 KiB send and receive buffers. The
    first 16 base blocks are kept for reuse; the rest go back on the
    next tick after close. The kernel owns the sysctls, so they persist
    across inet4.ko reloads.
  - inet4 offers RFC 7323 Window Scale with shift 1 when it can reserve
    128 KiB rings in each direction. SYN windows are unscaled. Once
    both sides offer the option, inet4 uses the peer's shift for the
    send window and advertises up to 131,070 bytes for receive. A missing
    peer option releases the larger rings and keeps the 8 KiB buffers.
    At most 64 connections reserve larger rings, about 16 MiB total
    plus page rounding on machines with about 128 MiB of default RAM.
    Connections fall back to the base buffers if the budget or memory
    runs out. This fixed budget needs no buffer-size sysctl.
  - Timestamps are optional in RFC 7323 and are deferred. The intended
    rates and receive windows do not require PAWS to distinguish old
    data after a sequence wrap on these links. For example, at a 100 ms
    round trip a full 128 KiB flight wraps 32-bit sequence space in
    about 55 minutes. There is no SACK or congestion control.
    [RFC 7323](https://www.rfc-editor.org/rfc/rfc7323.html)
  - Out-of-order segments are dropped and acknowledged; every segment
    with data is acknowledged at once.
  - A retransmission timeout (300 ms, doubling to 6 s) goes back to the
    oldest unacknowledged byte; after 12 the connection is dropped. A
    zero window is probed with one byte.
  - TIME_WAIT lasts 2 s, longer while the socket still has data to
    read. A RST in TIME_WAIT is ignored (RFC 1337); one in LAST_ACK or
    CLOSING lets the socket read what it has, then end of file. After
    the peer's FIN no window update is sent: the peer may be gone, and
    its RST used to throw away the data not yet read. Closing with
    unread data sends RST.
- **Tables.** The TCP directory (2187 pointers), UDP table, datagram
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
the PLIC on the boot hart. Without a MAC interrupt in the tree it
services the rings from the timer. Both paths periodically check PHY
link state. Frames heard while the interface is down, unsupported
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
| route [add default GW \| del default] | the default gateway |
| netstat | TCP and UDP sockets |
| ntpdate [-q] SERVER ... | Query IPv4 SNTP over UDP port 123 and optionally set realtime |
| ping [-c N] [-i MS] HOST | ICMP echo |
| nc [-u] [-T] HOST PORT, nc -l [-u] [-T] PORT | netcat, TCP or UDP; -T for files of trytes |
| tbytes [-d] [FILE] | trytes to bytes and back (the byte view) |
| wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL | HTTP/1.0 GET of http:// and https:// (TLS 1.3, the certificate checked against /etc/ssl/certs; -k skips the check), redirects followed; --tbytes: the body is the byte view of trytes (<tbytes.h>); ports/tls/wget.c |
| httpd [-p PORT] [-d DIR] [-u USER] | a small file server, a process per connection; -u: bind, then run as USER (the service: httpd) |

## Tests

The `dhcp` and `rv64dhcp` suites exercise the emulator lease, renewal,
rebinding, release, timeout and both boot configuration paths without
host sockets. The `rv64gmac` register model exercises DMA interrupt
acknowledgement, receive bursts and transmit completion.

The `inet` and `rv64inet` suites cover loopback TCP and UDP, ICMP,
HTTP in both directions and the emulator's TCP port forwarding.
`ssh` and `rv64ssh` exercise the same dropbear sessions and file
transfers on both machines. The `net` suite exercises the ternary
NIC from a bare program.
