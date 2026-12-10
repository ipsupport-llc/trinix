# iperf3 3.22.1 on trinix

Upstream iperf 3.22.1's src/, vendored from the release archive, less
the unit tests (t_*.c) and the library-only files. configure does not
run: iperf_config.h and version.h are written by hand, and iperf3.c is
`#include "main.c"` (a port's program is built from PROG.c). TCP and UDP
over IPv4 work; SCTP, IPv6, MPTCP, authentication (no OpenSSL),
TCP_INFO, TCP_CONGESTION, SO_MAX_PACING_RATE, sendfile zero copy, CPU
affinity, SO_BINDTODEVICE, don't-fragment, TCP_USER_TIMEOUT and UDP
GSO/GRO stay off, as configure would leave them on a system without
them. MSG_TRUNC (`--skip-rx-copy`) and the TCP keepalive options are on.

trinix changes, all in the wire format, and the same code on both
machines:

- An integer that goes over the network is written and read as octets
  through iperf_util.h's iperf_put32/iperf_get32 and their 64-bit
  pair, instead of `Nwrite(fd, (char *)&n, sizeof n)` and memcpy into
  datagrams: the JSON length before each control message, the
  server's error codes, the UDP header (seconds, microseconds, packet
  count) and the UDP connect message and reply. On a byte machine
  these are memcpy, so riscv64 sends exactly what upstream does. On
  trivm a uint32_t is one 27-trit word (three trytes), and its octets
  are its base-256 digits from the most significant, big endian as
  htonl() (the identity there) leaves them; a socket carries one octet
  per char.
- The UDP header's sizes are counted in octets (4, 4, 8), not with
  sizeof, which on trivm counts trytes.
- A state octet read from the control connection goes through
  iperf_state_octet: on trivm a char holds the octet's value, 0 to
  255, so ACCESS_DENIED (-1) and SERVER_ERROR (-2) arrive as 255 and
  254 and are turned back.

Outside the wire format:

- net.c's netannounce asks for an IPv6 wildcard to listen on both
  families. trinix has no IPv6, and its getaddrinfo says so with
  EAI_FAMILY (upstream expects socket() to fail with EAFNOSUPPORT
  instead, and then warns at every start); it then asks again for any
  family and listens on IPv4.
- trc has no `_Atomic` and trinix no <stdatomic.h> yet (C11 atomics
  are planned with the rest of the threads work), so HAVE_STDATOMIC_H is off and iperf3 prints
  upstream's warning that its 64-bit counters are not lock-free. Each
  counter has one writer, its stream's thread; the reporting thread
  reads it.

Text is ASCII on the wire (the JSON); a non-ASCII --extra-data string
from trivm would go out one code point per octet.

Tested by suite iperf3 (tests/iperf3/run.sh): a trivm and a riscv64 on
one hub, each a client of the other's server, TCP, reverse, UDP with
32- and 64-bit counters, JSON output, a busy server and a server's
rate limit (its error code over the control connection).

Provenance: iperf-3.22.1.tar.gz from
https://downloads.es.net/pub/iperf/, sha256
de018b5252e2a7068c89fac8b35a295d83334f2b7814aa9532a2a8107b04a4a9,
the same as the .sha256 published beside it.

The package carries licenses/iperf3.txt: the LICENSE above and the
notices of dscp.c (OpenSSH) and of the getline replacement in
iperf_util.c (NetBSD), which upstream's LICENSE does not list.
