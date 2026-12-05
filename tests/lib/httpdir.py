"""tests/lib/httpdir.py DIR [PORT] - serve DIR over HTTP on the host's
127.0.0.1 (the guest reaches it as 10.0.2.2), quietly: the mock
mirror.trinixos.com of docs/PKG.md for tests/pkg and ./trinix.sh. With
no PORT (or 0) a free one is taken; the port is printed on the first
line either way.

DIR/.flaky, when there, makes downloads break off: each line "PATH N"
gives the next N requests for PATH half the file under the whole
file's Content-Length, then the connection closes (the count is kept
in the file)."""
import functools
import http.server
import os
import sys
import threading

lock = threading.Lock()


def flaky(root, path):
    """True when this request for path is to break off (and counts it)"""
    f = os.path.join(root, ".flaky")
    with lock:
        try:
            lines = open(f).read().split("\n")
        except OSError:
            return False
        hit = False
        out = []
        for line in lines:
            w = line.split()
            if len(w) == 2 and w[0] == path and int(w[1]) > 0 and not hit:
                hit = True
                w[1] = str(int(w[1]) - 1)
            out.append(" ".join(w))
        if hit:
            open(f, "w").write("\n".join(out))
        return hit


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if not flaky(self.directory, self.path):
            return super().do_GET()
        data = open(os.path.join(self.directory, self.path.lstrip("/")), "rb").read()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data[:len(data) // 2])
        self.close_connection = True


def main():
    handler = functools.partial(Quiet, directory=sys.argv[1])
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), handler)
    print(srv.server_address[1], flush=True)
    srv.serve_forever()


main()
