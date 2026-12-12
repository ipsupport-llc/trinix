# Tryton networking: socket, select, urllib.request

Part of the Tryton contract (docs/TRYTON.md), split out by topic. A
subset of CPython's modules over trinix's sockets (docs/NET.md); every
program prints what CPython prints. The runtime is os/lib/tynet.c
(sockets, select), tyio.c (makefile files) and tyhttp.c (urlopen); the
compiler side is os/bin/ty/net.c and io.c.

## Sockets

`import socket` / `from socket import socket, AF_INET` etc. both work.
A part of tests/ty/net/sockets.ty; trinix and CPython print the same:

```python
import socket

srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", 0))
srv.listen(5)
c = socket.socket()
c.connect(srv.getsockname())
conn, peer = srv.accept()
c.sendall(b"hello, server\n")
print(conn.recv(100), peer[0])
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.bind(("127.0.0.1", 0))
u.settimeout(1)
try:
    u.recvfrom(100)
except socket.timeout as e:
    print(type(e).__name__, e)
```

```
b'hello, server\n' 127.0.0.1
TimeoutError timed out
```

- `socket.socket(family, type)` (AF_INET; SOCK_STREAM or SOCK_DGRAM)
  gives a `socket.socket`, an opaque object: it can be passed, returned,
  stored in a list and compared with `==` (identity), but not printed.
- `socket.create_connection((host, port), timeout=None)` connects a TCP
  socket and gives it the timeout (positional or keyword; whole seconds
  or None). The timeout applies to what the socket does afterwards; the
  connect itself waits as long as the kernel's connect does.
- Methods: `connect`, `bind`, `listen`, `accept` (returns
  `tuple[socket, tuple[str, int]]`), `send`, `sendall`, `recv`,
  `sendto`, `recvfrom` (returns `tuple[bytes, tuple[str, int]]`),
  `settimeout` (whole seconds, or None; `connect` does not time out
  in v1), `setsockopt`, `getsockname`, `getpeername`, `shutdown`,
  `fileno`, `close`, `makefile`; `with socket.socket() as s:` closes it
  at the end. `socket.gethostbyname(name)`.
- Addresses are `tuple[str, int]`; a host may be a name
  (`"localhost"`, /etc/hosts and DNS) and `""` is any address.
- Errors raise the OSError subclass for the errno with
  `[Errno N] text`: ConnectionRefusedError, ConnectionResetError,
  BrokenPipeError, ... The numbers and texts are trinix's (Linux's), so
  they differ from macOS's; the tests print only the class. A timeout
  raises TimeoutError("timed out") (socket.timeout is TimeoutError
  since Python 3.10). Data is bytes, one byte per char in the kernel.
- `select.select(rlist, wlist, xlist[, timeout])` over lists of
  sockets returns the three lists (poll underneath); timeout in whole
  seconds or None.
- `settimeout(0)` makes a socket non-blocking, as in CPython: `recv`,
  `accept` and `send` that would wait raise BlockingIOError, and `send`
  takes what fits and returns its count. An accepted socket starts with
  the listener's timeout in Tryton but blocking in CPython: set it.
  A send to a peer that left raises an OSError (no SIGPIPE).
  nn/trilm/serve.ty is an event loop built on these.
- The constants (`AF_INET` ...) have trinix's values.

## Unix-domain sockets

```python
import socket

a, b = socket.socketpair()
a.sendall(b"ping")
print(b.recv(16))                                   # b'ping'
srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv.bind("app.sock")
srv.listen(1)
cli = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
cli.connect("app.sock")
conn, addr = srv.accept()
```

trinix's AF_UNIX sockets (docs/NET.md "Unix-domain sockets"); the test
is tests/ty/usock.ty (the ty suite: no network needed). A program to
read and run in trinix: /usr/share/doc/examples/sockets.ty
(os/share/doc/examples/sockets.ty), `cd && ty /usr/share/doc/examples/sockets.ty`.

- `socket.socket(socket.AF_UNIX, type)` with the family written as
  that literal (or `AF_UNIX` imported) gives a unix socket: its
  addresses are paths, str, where an AF_INET socket's are
  `tuple[str, int]`. The type comes from the literal, as open()'s
  comes from its mode: bind(path), connect(path), sendto(data, path),
  accept() gives `(socket, str)`, recvfrom(n) gives `(bytes, str)`,
  getsockname() and getpeername() a str ("" for an unnamed socket).
- `socket.socketpair()` (AF_UNIX, SOCK_STREAM; `socketpair(AF_UNIX,
  SOCK_DGRAM)` too) gives two connected unix sockets.
- Everything else is as for any socket: send, sendall, recv, listen,
  settimeout, shutdown, close, `with`, makefile(), select.
- A `socket.socket` annotation takes either family (fcgi.listen
  returns one of each). The calls through such a name are the AF_INET
  forms: send, recv, listen, close and the rest work alike; accept()
  on a unix socket gives `(socket, ("", 0))`; bind and connect with a
  path need the unix socket's own name (its type from the literal), a
  tuple on a unix socket is an OSError.
- Data: a unix socket carries trytes in trinix, as a pipe does; recv()
  into a bytes stops the program (ValueError) if a tryte outside
  0..255 comes, which only a C program can send.
- Errors are CPython's: ConnectionRefusedError for a name no server
  holds, FileNotFoundError for no name, OSError `AF_UNIX path too long`
  past 107 characters.

## Files of a socket: makefile()

`sock.makefile(mode)` gives a buffered file over the socket, enough for
line protocols. From tests/ty/net/lines.ty, against the line server of
the test (tests/ty/net/server.py):

```python
import socket
from typing import BinaryIO

def command(w: BinaryIO, r: BinaryIO, line: str) -> str:
    w.write(line.encode() + b"\r\n")
    w.flush()
    return r.readline().decode().rstrip()

s = socket.create_connection((host, port), timeout=30)
r = s.makefile("rb")
w = s.makefile("wb")
print(r.readline())
print(command(w, r, "ECHO hello"))
```

```
b'220 ready\r\n'
250 HELLO
```

- The mode is a string literal: `"rb"`, `"wb"`, `"rwb"` give a file of
  bytes (type `typing.BinaryIO` in annotations); `"r"` (the default),
  `"w"`, `"rw"` a file of str (`typing.TextIO`), UTF-8.
- `read(n)` returns n bytes (or characters) unless the stream ends
  first, `read()` all of it, `readline()` one line with its newline (b""
  or "" at the end), `for line in f:` the lines; `write(x)` returns the
  length and buffers until `flush()`, `close()` or 8 KB, as CPython's
  buffered writers do. `close()`; `with s.makefile("rb") as f:`.
- Text files read with universal newlines: `"\r\n"` and `"\r"` come in
  as `"\n"`, as CPython's TextIOWrapper does. Text reads and write
  counts measure code points. Invalid UTF-8 raises UnicodeDecodeError.
- Reading a file opened for writing raises UnsupportedOperation
  (`read`; `not readable` for text), a closed file ValueError (`read of
  closed file`; `I/O operation on closed file.` for text).
  UnsupportedOperation is an OSError and a ValueError, as in CPython.
- `sock.close()` while a file of it is open closes the socket when the
  last file is closed, as in CPython.

## urllib.request

`urllib.request.urlopen(url, data=None, timeout=None, context=None)`
(data must be None: GET only) sends an HTTP/1.1 GET with
`Connection: close` and `Accept-Encoding: identity` and returns the
response with the head read; the body is read when the program asks
for it, from a Content-Length, chunked transfer encoding (extensions and
trailers skipped), or up to the end of the connection. From
tests/ty/net/stream.ty, where /stream sends its second part only after
the program has fetched /release:

```python
s = urllib.request.urlopen(base + "/stream")
print(s.readline())
print(urllib.request.urlopen(base + "/release").read())
print(s.read())
```

```
b'first part\n'
b'released\n'
b'second part, after /release\n'
```

- The response has `.read()` (the rest of the body, then b""),
  `.read(n)` (n bytes unless the body ends), `.readline()`, `for line
  in r:`, `.status`, `.reason`, `.getcode()`, `.getheader(name)` (the
  header must be there: Tryton v1 cannot return None) and
  `.getheader(name, default)`, `.close()`, and `with`.
- Up to five redirects are followed. A status of 400 or more raises
  urllib.error.HTTPError (`HTTP Error 404: File not found`, `e.code`);
  a failed connection raises URLError (`<urlopen error ...>`), as in
  CPython. The connection is closed when the body has been read.
- `timeout` is in whole seconds and applies to every read. `context`
  is an ssl.SSLContext for https:// (see TLS below).

## Tests

`tests/ty/net.sh` (the `tynet` suite) runs tests/ty/net/*.ty under the
host's python3 and inside trinix in a boot with the NIC (`trivm -n`):
sockets on 127.0.0.1 inside one process (TCP both ways, UDP, select, a
timeout, a refused connection, `with`, makefile, non-blocking sockets), urlopen and a line
protocol against servers the test runs on the host
(tests/ty/net/server.py: files, /chunked, /stream and /release, and a
line server). In NAME.args `@BASE@` becomes the HTTP server's URL
(`http://127.0.0.1:PORT` for python3, `http://10.0.2.2:PORT`, the
emulator's gateway, inside trinix), `@HOST@` that host and `@LPORT@` the
line server's port. `TY_TESTS="a b" sh tests/ty/net.sh` runs only those
programs.

## TLS: ssl and https

`import ssl` and `https://` in urlopen use trinix's TLS 1.3 client
(ports/tls; TRINIX.md there says what it does and checks). ty links
/usr/lib/libtls.a into programs that import ssl or urllib.request.
From tests/ty/net/tls.ty, against a test server with its own CA:

```python
import socket, ssl

ctx = ssl.create_default_context(cafile=sys.argv[4])
with ctx.wrap_socket(socket.create_connection((host, port)), server_hostname="tls.test") as s:
    print(s.version(), s.cipher())
try:
    ctx.wrap_socket(socket.create_connection((host, port)), server_hostname="wrong.test")
except ssl.SSLCertVerificationError as e:
    print(type(e).__name__, e.verify_code, e.verify_message)
```

```
TLSv1.3 ('TLS_CHACHA20_POLY1305_SHA256', 'TLSv1.3', 256)
SSLCertVerificationError 62 Hostname mismatch, certificate is not valid for 'wrong.test'.
```

- `ssl.create_default_context(cafile=None)`: certificates are checked
  and so is the host name; the trust store is cafile, or the system's
  bundle /etc/ssl/certs/ca-certificates.crt without it (Mozilla's roots,
  ports/tls/TRINIX.md). `ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)` starts
  with an empty store; `load_verify_locations(cafile)` and
  `load_default_certs()` add to it. The type is `ssl.SSLContext`.
  Settings (`check_hostname`, `verify_mode`, ciphers) are not in v1.
- `ctx.wrap_socket(sock, server_hostname=name)` does the handshake and
  returns an `ssl.SSLSocket` (a `socket.socket` in Tryton): `send`,
  `sendall`, `recv`, `makefile`, `close`, `with`, `settimeout`, plus
  `version()` ("TLSv1.3") and `cipher()` (name, version, bits). As in
  CPython, sock is detached (its fileno() is -1) and server_hostname is
  required.
- `urlopen("https://...", context=ctx)`; without context the default
  one. TLS errors in urlopen raise URLError, as in CPython.
- Errors: ssl.SSLCertVerificationError (also ssl.CertificateError; an
  SSLError and a ValueError) with `verify_code` and `verify_message`
  equal to CPython's (OpenSSL's codes), `e.errno` 1; ssl.SSLError for
  alerts and protocol errors, ssl.SSLEOFError for a connection cut
  inside a record. `str(e)` has OpenSSL's reason (`[SSL:
  CERTIFICATE_VERIFY_FAILED] certificate verify failed: ...`) but not
  CPython's `(_ssl.c:NNNN)` at the end, and the texts of other errors
  differ from OpenSSL's: print `type(e).__name__` and the verify
  attributes.
- TLS 1.3 only, X25519, TLS_CHACHA20_POLY1305_SHA256 and
  TLS_AES_128_GCM_SHA256; no revocation checks.
