import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import struct
import zlib


def pkt(data):
    return ('%04x' % (len(data) + 4)).encode() + data


def oid(kind, data):
    return hashlib.sha1(kind.encode() + b' ' + str(len(data)).encode() + b'\0' + data).digest()


def entry(kind, data):
    n = len(data)
    first = kind * 16 + n % 16
    n //= 16
    out = bytearray()
    for unused in range(8):
        if not n:
            break
        out.append(first + 128)
        first = n % 128
        n //= 128
    assert not n
    out.append(first)
    return bytes(out) + zlib.compress(data)


def pack(body, count):
    data = b'PACK' + struct.pack('>II', 2, count) + body
    return data + hashlib.sha1(data).digest()


def fixture(name):
    blob = b'overwritten\n'
    tree = b'100644 ' + name + b'\0' + oid('blob', blob)
    extra = b''
    count = 3
    if name == b'symlink':
        target = b'/outside'
        sub = b'100644 f\0' + oid('blob', blob)
        tree = b'120000 link\0' + oid('blob', target) + b'40000 link\0' + oid('tree', sub)
        extra = entry(3, target) + entry(2, sub)
        count += 2
    commit = b'tree ' + oid('tree', tree).hex().encode() + b'\nauthor Test <t@host> 1 +0000\ncommitter Test <t@host> 1 +0000\n\ntest\n'
    return oid('commit', commit).hex(), pack(entry(3, blob) + extra + entry(2, tree) + entry(1, commit), count)


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        self.request.settimeout(10)
        super().setup()

    def do_GET(self):
        case = self.path.split('/')[1]
        sha, unused = fixture(b'../escaped' if case == 'badname' else b'symlink' if case == 'symlink' else b'f')
        ref = 'refs/tags/../../config' if case == 'badref' else 'refs/heads/main'
        if case == 'badsha':
            sha = 'not-a-sha'
        data = pkt(b'# service=git-upload-pack\n') + b'0000'
        data += pkt((sha + ' ' + ref + '\0symref=HEAD:refs/heads/main\n').encode()) + b'0000'
        self.reply(data)

    def do_POST(self):
        size = int(self.headers.get('Content-Length', '0'))
        if size > 65536:
            self.send_error(413)
            return
        self.rfile.read(size)
        case = self.path.split('/')[1]
        unused, data = fixture(b'../escaped' if case == 'badname' else b'symlink' if case == 'symlink' else b'f')
        if case == 'badpack':
            data = data[:-1] + bytes([data[-1] ^ 1])
        elif case == 'badsize':
            data = pack(b'\x31' + zlib.compress(b'wrong length'), 1)
        elif case == 'selfdelta':
            data = pack(b'\x60\x00' + zlib.compress(b''), 1)
        self.reply(pkt(b'NAK\n') + data)

    def reply(self, data):
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


server = HTTPServer(('127.0.0.1', 0), Handler)
server.timeout = 1
print(server.server_port, flush=True)
for request in range(3600):
    server.handle_request()
server.server_close()
