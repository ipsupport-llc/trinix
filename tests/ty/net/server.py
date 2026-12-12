# tests/ty/net/server.py OUTDIR - the host side of tests/ty/net.sh: an
# HTTP server on 127.0.0.1 (the guest reaches it as 10.0.2.2) serving
# OUTDIR/www, plus /chunked (HTTP/1.1, chunked), /stream (a first line,
# then the rest only after a request for /release: proves that urlopen
# streams), a line server ("220 ready", ECHO x -> "250 X", QUIT), and the
# same HTTP over TLS 1.3 with the certificates of tests/ty/net/pki.sh in
# OUTDIR/pki: A (RSA, TLS_CHACHA20_POLY1305_SHA256 only) and B (ECDSA
# with an intermediate, TLS_AES_128_GCM_SHA256 only); POST /echo returns
# the body reversed; C and D have the bad certificates C and D (forged
# issuer, expired). Without OUTDIR/pki/a.pem the TLS ports are 0. It
# writes "HTTP LINE TLSA TLSB TLSC TLSD" (ports) to OUTDIR/port and runs
# until killed.
import http.server, os, socketserver, ssl, sys, threading

out = sys.argv[1]
www = os.path.join(out, "www")
os.makedirs(os.path.join(www, "sub"), exist_ok=True)
with open(os.path.join(www, "hello.txt"), "w") as f:
    f.write("hello from the host\n")
with open(os.path.join(www, "big.txt"), "w") as f:
    f.write("".join("line %d of a file the guest fetches over HTTP\n" % i for i in range(2000)))
with open(os.path.join(www, "bytes.bin"), "wb") as f:
    f.write(bytes(range(256)) * 4)
with open(os.path.join(www, "sub", "index.html"), "w") as f:
    f.write("the index of sub/, after a redirect\n")

release = threading.Event()


class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k): super().__init__(*a, directory=www, **k)
    def log_message(self, *a): pass

    def do_GET(self):
        if self.path == "/chunked":
            self.protocol_version = "HTTP/1.1"
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Content-Type", "text/plain")
            self.send_header("Connection", "close")
            self.end_headers()
            parts = [b"first line\nsecond ", b"line\n", b"x" * 5000 + b"\n", b"last line, no newline"]
            for p in parts:
                self.wfile.write(b"%x;ext=1\r\n%s\r\n" % (len(p), p))
            self.wfile.write(b"0\r\nX-Trailer: yes\r\n\r\n")
            self.close_connection = True
        elif self.path == "/stream":
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            self.wfile.write(b"first part\n")
            self.wfile.flush()
            release.wait(120)
            release.clear()
            self.wfile.write(b"second part, after /release\n")
        elif self.path == "/release":
            release.set()
            self.send_response(200)
            self.send_header("Content-Length", "9")
            self.end_headers()
            self.wfile.write(b"released\n")
        else:
            super().do_GET()

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body[::-1])


class TLSServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    # a failed handshake (the tests make some) must not stop the server
    def get_request(self):
        sock, addr = self.socket.accept()
        try:
            return self.ctx.wrap_socket(sock, server_side=True), addr
        except (ssl.SSLError, OSError):
            sock.close()
            raise

    def handle_error(self, request, client_address):
        pass


def tls_server(cert, key, suite):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.set_ciphersuites(suite)
    ctx.load_cert_chain(os.path.join(out, "pki", cert), os.path.join(out, "pki", key))
    srv = TLSServer(("127.0.0.1", 0), H)
    srv.ctx = ctx
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv.server_address[1]


class Line(socketserver.StreamRequestHandler):
    def handle(self):
        self.wfile.write(b"220 ready\r\n")
        for line in self.rfile:
            cmd = line.decode().rstrip("\r\n")
            if cmd.startswith("ECHO "):
                self.wfile.write(b"250 " + cmd[5:].upper().encode() + b"\r\n")
            elif cmd == "QUIT":
                self.wfile.write(b"221 bye\r\n")
                return
            else:
                self.wfile.write(b"500 what?\r\n")


class LineServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    daemon_threads = True
    allow_reuse_address = True


srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
srv.daemon_threads = True
line = LineServer(("127.0.0.1", 0), Line)
threading.Thread(target=line.serve_forever, daemon=True).start()
tls = [0, 0, 0, 0, 0]                  # no test CA: no TLS servers (five of them below)
if os.path.exists(os.path.join(out, "pki", "d.pem")):
    tls = [tls_server("a.pem", "a.key", "TLS_CHACHA20_POLY1305_SHA256"),
           tls_server("b.pem", "b.key", "TLS_AES_128_GCM_SHA256"),
           tls_server("c.pem", "a.key", "TLS_CHACHA20_POLY1305_SHA256"),
           tls_server("d.pem", "a.key", "TLS_CHACHA20_POLY1305_SHA256"),
           tls_server("a.pem", "a.key", "TLS_AES_256_GCM_SHA384")]
with open(os.path.join(out, "port.tmp"), "w") as f:
    f.write("%d %d %d %d %d %d %d\n" % tuple([srv.server_address[1], line.server_address[1]] + tls))
os.rename(os.path.join(out, "port.tmp"), os.path.join(out, "port"))
srv.serve_forever()
