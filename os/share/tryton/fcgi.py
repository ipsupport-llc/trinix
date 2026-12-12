"""fcgi - the FastCGI 1.0 protocol for Tryton programs (docs/TRYTON-WEB.md).

A record is an 8-byte header (version, type, request id, content
length, padding length), the content and its padding. record(), pairs()
and scan() are the codec over bytes, unit-testable with no socket;
request() and reply() use them over a socket.socket of either family
(AF_UNIX as socket paths, AF_INET as host:port). httpd(8) plays the
client: one connection per request, keep-conn off, so a responder reads
one request per accepted connection.
"""

import os
import socket

VERSION = 1
BEGIN_REQUEST = 1
ABORT_REQUEST = 2
END_REQUEST = 3
PARAMS = 4
STDIN = 5
STDOUT = 6
STDERR = 7
RESPONDER = 1
REQUEST_COMPLETE = 0
MAXCONTENT = 65535            # a record's content is a 16-bit length


class Closed(Exception):
    """the client went away before its request was read"""
    pass


def record(rtype: int, rid: int, content: bytes) -> bytes:
    """one record, padded to the 8-byte alignment the spec asks"""
    pad = -len(content) % 8
    return (bytes([VERSION, rtype, rid // 256, rid % 256,
                   len(content) // 256, len(content) % 256, pad, 0]) +
            content + bytes(pad))


def stream(rtype: int, rid: int, data: bytes) -> bytes:
    """data as records of at most MAXCONTENT, then the empty record that
    ends the stream (an empty input still ends it)"""
    out = b""
    i = 0
    while i < len(data):
        out += record(rtype, rid, data[i:i + MAXCONTENT])
        i += MAXCONTENT
    return out + record(rtype, rid, b"")


def _plen(n: int) -> bytes:
    """a name-value length: one byte under 128, four (high bit set) over"""
    if n < 128:
        return bytes([n])
    return bytes([n // 16777216 | 128, n // 65536 % 256, n // 256 % 256, n % 256])


def pairs(d: dict[str, str]) -> bytes:
    """the PARAMS content for a name-value dict"""
    out = b""
    for k in d:
        out += _plen(len(k)) + _plen(len(d[k])) + k.encode() + d[k].encode()
    return out


def unpairs(b: bytes, d: dict[str, str]) -> None:
    """the name-value pairs of a PARAMS content into d; ValueError on
    a truncated or malformed one"""
    i = 0
    while i < len(b):
        nl = b[i]
        i += 1
        if nl > 127:
            if i + 3 > len(b):
                raise ValueError("bad PARAMS: a truncated length")
            nl = nl % 128 * 16777216 + b[i] * 65536 + b[i + 1] * 256 + b[i + 2]
            i += 3
        if i >= len(b):
            raise ValueError("bad PARAMS: a truncated length")
        vl = b[i]
        i += 1
        if vl > 127:
            if i + 3 > len(b):
                raise ValueError("bad PARAMS: a truncated length")
            vl = vl % 128 * 16777216 + b[i] * 65536 + b[i + 1] * 256 + b[i + 2]
            i += 3
        if i + nl + vl > len(b):
            raise ValueError("bad PARAMS: a truncated pair")
        d[b[i:i + nl].decode()] = b[i + nl:i + nl + vl].decode()
        i += nl + vl


def scan(buf: bytes) -> tuple[int, int, bytes, bytes]:
    """the first record in buf as (type, request id, content, the rest).
    ValueError 'incomplete record' while buf is too short, 'bad record'
    for a version that is not FastCGI 1."""
    if len(buf) < 8:
        raise ValueError("incomplete record")
    if buf[0] != VERSION:
        raise ValueError("bad record: version")
    clen = buf[4] * 256 + buf[5]
    total = 8 + clen + buf[6]
    if len(buf) < total:
        raise ValueError("incomplete record")
    return buf[1], buf[2] * 256 + buf[3], buf[8:8 + clen], buf[total:]


def request(c: socket.socket) -> tuple[int, dict[str, str], bytes]:
    """the request on c as (request id, params, body): records until an
    empty PARAMS ends the name-value pairs and an empty STDIN the body.
    Closed when the client leaves first, ValueError on malformed input.
    ABORT_REQUEST and the management record types are skipped."""
    params: dict[str, str] = {}
    body = b""
    raw = b""
    rid = 0
    body_done = False
    while not body_done:
        while True:
            try:
                t, rid, content, raw = scan(raw)
                break
            except ValueError as e:
                if str(e) != "incomplete record":
                    raise
                got = c.recv(4096)
                if len(got) == 0:
                    raise Closed()
                raw += got
        if t == PARAMS:
            if len(content) == 0:
                pass                    # PARAMS done; STDIN still open
            else:
                unpairs(content, params)
        elif t == STDIN:
            if len(content) == 0:
                body_done = True
            else:
                body += content
        elif t == BEGIN_REQUEST:
            if len(content) < 2 or content[0] * 256 + content[1] != RESPONDER:
                raise ValueError("bad record: not the responder role")
        # BEGIN was seen or not: PARAMS/STDIN drive the state, the rest is skipped
    return rid, params, body


def reply(c: socket.socket, rid: int, out: bytes, err: bytes) -> None:
    """the CGI reply: STDOUT records, STDERR when there is any, then
    END_REQUEST with protocol status REQUEST_COMPLETE"""
    msg = stream(STDOUT, rid, out)
    if len(err) > 0:
        msg += stream(STDERR, rid, err)
    msg += record(END_REQUEST, rid, bytes([0, 0, 0, 0, REQUEST_COMPLETE, 0, 0, 0]))
    c.sendall(msg)


def listen(addr: str) -> socket.socket:
    """'unix:/path' or 'host:port' as a bound and listening socket.
    A stale unix path is unlinked first. A unix socket is its owner's
    and its group's (0660): run the app with the web server's group
    (httpd) as its own, so httpd may connect and other users may not."""
    if addr.startswith("unix:"):
        u = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        path = addr[5:]
        try:
            os.remove(path)
        except OSError:
            pass
        u.bind(path)
        os.chmod(path, 0o660)
        u.listen(16)
        return u
    i = addr.find(":")                      # host names have no colon here
    if i < 0:
        raise ValueError("fcgi.listen: want unix:/path or host:port, got " + addr)
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((addr[:i], int(addr[i + 1:])))
    s.listen(16)
    return s


def accept(srv: socket.socket) -> socket.socket:
    """the next connection on a listen() socket"""
    conn, peer = srv.accept()
    return conn
