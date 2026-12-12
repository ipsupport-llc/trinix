# SOCKET(2)

## NAME

socket, bind, connect, listen, accept, getsockname, getpeername, send, sendto, recv, recvfrom, shutdown, setsockopt, getsockopt, socketpair, socketcall - network and local sockets

## SYNOPSIS

    #include <sys/socket.h>

    int socket(int family, int type, int proto);
    int bind(int fd, const struct sockaddr *a, socklen_t alen);
    int connect(int fd, const struct sockaddr *a, socklen_t alen);
    int listen(int fd, int backlog);
    int accept(int fd, struct sockaddr *a, socklen_t *alen);
    int getsockname(int fd, struct sockaddr *a, socklen_t *alen);
    int getpeername(int fd, struct sockaddr *a, socklen_t *alen);
    ssize_t send(int fd, const void *buf, size_t n, int flags);
    ssize_t sendto(int fd, const void *buf, size_t n, int flags,
                   const struct sockaddr *a, socklen_t alen);
    ssize_t recv(int fd, void *buf, size_t n, int flags);
    ssize_t recvfrom(int fd, void *buf, size_t n, int flags,
                     struct sockaddr *a, socklen_t *alen);
    int shutdown(int fd, int how);
    int setsockopt(int fd, int level, int name, const void *val, socklen_t len);
    int getsockopt(int fd, int level, int name, void *val, socklen_t *len);
    int socketpair(int family, int type, int proto, int sv[2]);

    long _socketcall(long n, long *args);     /* the call, 64 */

## DESCRIPTION

A socket is a descriptor for one end of a connection or of a datagram
exchange. read(2), write(2), close(2), poll(2), fcntl(2)'s
`O_NONBLOCK` and ioctl(2)'s FIONBIO work on it as on other files.

### Families and types

- **AF_UNIX** (1): local sockets named by a path, always there. Types
  SOCK_STREAM and SOCK_DGRAM, both reliable and in order. They carry
  any char unchanged, as a pipe does.
- **AF_INET** (2): IPv4, once the inet4.ko module is loaded (insmod(8));
  before that socket gives EAFNOSUPPORT. SOCK_STREAM is TCP,
  SOCK_DGRAM is UDP, and `SOCK_DGRAM` with `IPPROTO_ICMP` is a ping
  socket anyone may open; SOCK_RAW is for root. Data on the network
  is bytes: a char outside 0..255 is sent modulo 256. Addresses are
  numbers in host order, which is network order here. TCP negotiates
  window scaling when the peer offers it and larger buffers are
  available.

*type* may have `SOCK_NONBLOCK` added. `SOCK_CLOEXEC` is 0 and does
nothing; use fcntl(2).

### The calls

- **socket** makes an unconnected socket and returns its descriptor.
- **bind** gives it the local address *a*. For AF_UNIX this makes a
  socket node at the path, with mode 0777 less the umask, owned by the
  caller; the path must not exist (servers unlink first). Closing the
  socket leaves the node. For AF_INET a port below 1024 needs root.
- **connect** connects to the address *a*. A stream connect waits until
  the connection is made; a non-blocking one returns EINPROGRESS, then
  EALREADY while it is under way. An AF_UNIX connect needs write
  permission on the node and completes at once, the connection waiting
  in the listener's queue. On a datagram socket connect sets the
  default destination.
- **listen** lets a stream socket take connections, queueing up to
  *backlog* of them, but at most the sysctl `net.core.somaxconn`
  (512 by default).
- **accept** waits for a connection, returns a new socket for it and,
  if *a* is not null, stores the peer's address there and its length
  at *alen* (no more than *alen* said there was room for).
- **getsockname** and **getpeername** give the local and the peer's
  address in the same way.
- **send** and **sendto** send *n* units, sendto to the address *a*
  for a socket that is not connected. A stream socket may send part
  and return that count. AF_UNIX datagrams go whole up to one page
  (2187 trytes on trivm, 4096 bytes on riscv64). IPv4 sends up to
  32,740 bytes of UDP payload or 32,748 bytes of raw or ICMP payload,
  fragmenting at the interface MTU. Larger sends give EMSGSIZE.
  After the peer has closed, or after shutdown for writing, the sender
  gets SIGPIPE and EPIPE.
- **recv** and **recvfrom** receive at most *n* units. Streams and
  AF_UNIX datagrams are capped at one page per call. IPv4 datagrams
  are delivered after reassembly, up to 32 KiB including the IP
  header for raw and ping sockets. A short buffer truncates a
  datagram. recvfrom also stores the sender's address. A stream
  socket gives 0 at end of data. `MSG_PEEK` leaves the data to be read
  again.
- **shutdown** closes one direction: `SHUT_RD` (0), `SHUT_WR` (1) or
  `SHUT_RDWR` (2). Reads after SHUT_RD give 0.
- **setsockopt**: `SO_RCVTIMEO` and `SO_SNDTIMEO` at `SOL_SOCKET` take
  a `struct timeval`; a receive, accept or send that waits longer
  fails with EAGAIN. `IP_TTL` at `IPPROTO_IP` takes an int, 1 through
  255, for an IPv4 TCP, UDP, raw or ping socket. Every other option is
  accepted and does nothing.
- **getsockopt**: `SO_PEERCRED` of an AF_UNIX socket gives `struct
  ucred`, the peer's pid, uid and gid when it connected (libc's
  getpeereid uses it). `IP_TTL` at `IPPROTO_IP` reads the IPv4 TTL as
  an int. Any other option reads as an int 0.
- **socketpair** makes two connected AF_UNIX sockets of either type.

A call that waits (accept, a blocking connect, a receive with nothing
to read, a send with no room) runs again after a signal handler, and a
socket made non-blocking gives EAGAIN instead.

### socketcall

The kernel has one call for all of these, `socketcall(n, args)` (64),
as Linux/i386 does: *args* points to six words, the function's
arguments in order. The numbers are 1 socket, 2 bind, 3 connect,
4 listen, 5 accept, 6 getsockname, 7 getpeername, 8 socketpair,
11 sendto, 12 recvfrom, 13 shutdown, 14 setsockopt, 15 getsockopt;
send and recv are sendto and recvfrom without an address. At the
kernel, setsockopt's value is a word of milliseconds for the two
timeouts, or a word with the TTL for IP_TTL.

## EXIT STATUS

socket and accept return a descriptor; send, sendto, recv and recvfrom
the number of units; the others 0. On failure -1 and `errno`.

### Errors

- **EBADF**: *fd* is not open. **ENOTSOCK**: it is not a socket.
- **EAFNOSUPPORT**: an unknown family, or AF_INET without inet4.ko.
- **EPROTOTYPE**: a type the family does not have, or the wrong type
  at an AF_UNIX name.
- **EPROTONOSUPPORT**: a protocol the family does not have.
- **EINVAL**: an address shorter than 3 or too long, a negative length,
  a bad *how*, or an operation the socket's state does not allow.
- **EADDRINUSE**: the address or path is taken.
- **EADDRNOTAVAIL**: not one of this host's addresses.
- **EACCES**: a port below 1024 without root; no write permission on
  an AF_UNIX node.
- **EPERM**: SOCK_RAW without root.
- **ECONNREFUSED**: nothing listens there, or an AF_UNIX listener's
  queue is full.
- **ENETUNREACH**: no route to the address.
- **EINPROGRESS**, **EALREADY**: a non-blocking connect under way.
- **EISCONN**, **ENOTCONN**: already connected, or not connected.
- **EDESTADDRREQ**: a datagram with no address and no default one.
- **EAGAIN**: non-blocking and not ready, or a timeout passed.
- **EPIPE**: the connection is closed for writing; SIGPIPE comes with
  it.
- **EMSGSIZE**: a datagram exceeds its socket family's size limit.
- **ENOBUFS**: no room in the system's tables or the receiver's queue,
  or `net.inet4.tcp.max_conns` reached.
- **EOPNOTSUPP**: listen or accept on a socket type without them.
- **ENOPROTOOPT**: getsockopt where the family has no such option.
- **EMFILE**, **ENFILE**: no free descriptor, or the system's open
  files are at `kernel.maxfiles`.
- **EFAULT**: an argument is outside the process.

## FILES

- `/usr/share/doc/reference/NET.md`: the network stack, the AF_UNIX
  family and their limits.
- `/proc/sys/net`: the network sysctls.

## STANDARDS

POSIX.1, with these differences. The *flags* of send and sendto are
ignored: `MSG_DONTWAIT` and `MSG_NOSIGNAL` have no effect, so a closed
peer always raises SIGPIPE; of the receive flags only `MSG_PEEK` is
acted on. libc's setsockopt drops every option but the two timeouts and
IP_TTL, so `SO_REUSEADDR`, `SO_KEEPALIVE` and `SO_LINGER` do nothing,
and getsockopt's `SO_ERROR` always reads 0. There is no sendmsg or
recvmsg, so no descriptors are passed; no IPv6, no SOCK_SEQPACKET, no
abstract AF_UNIX names. A blocking call ended by a signal handler
fails with EINTR, or is made again when the handler has SA_RESTART
(intro(2)).

## SEE ALSO

read(2), write(2), close(2), poll(2), fcntl(2), ioctl(2), unlink(2), nc(1), netstat(1), insmod(8), sysctl(8)
