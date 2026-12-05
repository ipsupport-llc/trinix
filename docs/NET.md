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
  the real destination and relays replies. DNS to 10.0.2.3:53 goes to
  the host's resolver, and its replies come back from 10.0.2.3:53.
  Replies from the host's 127.0.0.1 come back from 10.0.2.2. A mapping
  unused for two minutes is dropped.
- **TCP.**
  - The gateway ends the guest's connection itself and opens a host TCP
    socket to the destination (10.0.2.2 means 127.0.0.1).
  - It answers SYN with SYN-ACK once the host connect succeeds, or RST
    if it fails.
  - Data, ACKs, windows, FIN and RST are relayed. MSS is 1460, there is
    no SACK, and segments the guest has not acknowledged are
    retransmitted after 200 ms.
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

- No IP fragments either way: fragmented packets from the guest are
  dropped, and so is a UDP reply that would not fit in one frame.
- No ICMP errors are relayed (no "port unreachable" for UDP, no
  "time exceeded"); a refused TCP connect becomes an RST.
- TCP has no window scaling, SACK or timestamps, so a connection moves
  at most 64 KB per round trip. Retransmissions back off from 200 ms to
  1.6 s; after 15 unanswered ones the connection is reset. At most 256
  TCP connections and 64 UDP/ICMP mappings.
- The subnet holds only 10.0.2.2 and 10.0.2.3: packets to other 10.0.2.x
  addresses, broadcast and multicast are dropped.

A transfer that stalls: `kill -USR1` to the emulator writes the
gateway's state to `$TMPDIR/trivm-PID-net.txt` (nic.c, tcp.c
`tcp_dump`): the frames queued for the guest, and for each TCP
connection its state, `slen` (bytes from the host the guest has not
acknowledged; at 64 KB the gateway stops reading the host), the
guest's window `wnd`, `una`/`nxt`/`max` from the initial sequence
number, the retransmissions `tries` and the ms to the timer.

## The kernel side

The network has three layers. On trivm, the driver and IPv4 load as
modules (docs/OS.md "Modules"). RV64 links both into the kernel.

| layer | where | what |
|---|---|---|
| core | os/kernel/net.c, net.h | network devices, lo, ethertype dispatch, the socket layer, socketcall |
| driver | os/modules/tnic.h, machine adapters in arch/ | the NIC above: eth0, IRQ 4 |
| family | os/modules/inet4.c, inet4/*.h | ARP, IPv4, ICMP, UDP, TCP, AF_INET sockets |

The core knows no protocol, so IPv6 can be a second family module
(inet6.ko) next to inet4 without changing it.

- **Devices.** A driver fills a `struct netdev` (name, MAC, MTU, xmit)
  and calls `netdev_register`, which gives it an ifindex. Each received
  frame goes to `net_rx`, which hands it to whoever registered its
  ethertype (`net_register_proto`).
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
- **ARP.** A 16-entry cache; a packet waiting for an answer is held (one
  per next hop) and sent when the reply comes.
- **IP.** No fragments (they are dropped; the gateway's MTU is the same
  1500) and no options. ICMP answers echo requests and sends port
  unreachable for UDP.
- **UDP.** 16 sockets, each queueing up to 6 datagrams of up to 1500
  bytes; more are dropped.
- **TCP.** Up to `net.inet4.tcp.max_conns` connections (default 256,
  at most 2187), with 8 KB send and receive buffers each.
  - A connection's block (about 7.5 frames with its buffers) is taken
    from frames when it opens; the first 16 are kept for reuse, the
    rest go back on the next tick after they close. Listeners, TIME_WAIT
    and connections not yet accepted count too; `net.inet4.tcp.conns`
    is how many there are now. Beyond max_conns `socket()` fails with
    ENOBUFS and a SYN to a listener is dropped (the peer tries again).
    Lowering it below what is in use only refuses new ones.
  - The sysctls are the kernel's (net.c), so they exist, and keep their
    values, while inet4.ko is not loaded.
  - RFC 793 states and an MSS option. No window scaling, SACK or
    congestion control: the peer's window is the only limit.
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
- **Tables.** The TCP directory (2187 pointers) and the UDP table live
  in frames that mod_init allocates, so the module's image stays small
  (insmod copies it all); rmmod gives them back with every TCP block.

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

init runs /etc/rc.net before /etc/rc. It loads inet4 and tnic, the
same modules on both machines. Loopback works without a NIC on either
machine. If eth0 exists, /etc/rc.net configures it as 10.0.2.15/24
with gateway 10.0.2.2. Installations keep local /etc/rc.net files.
On an older RV64 image an install replaces an rc.net that still has
the module-only early exit (`[ -f /lib/modules/inet4.o ] || exit 0`)
with the current one, hand edits included; any other rc.net is kept. The servers, httpd on
port 80 and dropbear (ssh) on port 22, are services, off until
/etc/rc.conf enables them (docs/OS.md "Services": `service httpd
enable`, `service dropbear enable`).

| tool | what |
|---|---|
| ifconfig [IFACE [ADDR] [netmask M] [up\|down]] | devices, addresses, counters |
| route [add default GW \| del default] | the default gateway |
| netstat | TCP and UDP sockets |
| ping [-c N] [-i MS] HOST | ICMP echo |
| nc [-u] [-T] HOST PORT, nc -l [-u] [-T] PORT | netcat, TCP or UDP; -T for files of trytes |
| tbytes [-d] [FILE] | trytes to bytes and back (the byte view) |
| wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL | HTTP/1.0 GET of http:// and https:// (TLS 1.3, the certificate checked against /etc/ssl/certs; -k skips the check), redirects followed; --tbytes: the body is the byte view of trytes (<tbytes.h>); ports/tls/wget.c |
| httpd [-p PORT] [-d DIR] [-u USER] | a small file server, a process per connection; -u: bind, then run as USER (the service: httpd) |

## Tests

The `inet` and `rv64inet` suites cover loopback TCP and UDP, ICMP,
HTTP in both directions and the emulator's TCP port forwarding.
`ssh` and `rv64ssh` exercise the same dropbear sessions and file
transfers on both machines. The `net` suite exercises the ternary
NIC from a bare program.
