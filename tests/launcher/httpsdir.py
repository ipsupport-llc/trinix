"""tests/launcher/httpsdir.py DIR CERT KEY - serve DIR over HTTPS on the
host's 127.0.0.1 with the certificate CERT (and its key KEY), quietly:
the fake mirror.trinixos.com of tests/launcher, for install.sh and
`trinix update`, which fetch over HTTPS only. A free port is taken and
printed on the first line."""
import functools
import http.server
import ssl
import sys


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def main():
    handler = functools.partial(Quiet, directory=sys.argv[1])
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(sys.argv[2], sys.argv[3])
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    print(srv.server_address[1], flush=True)
    srv.serve_forever()


main()
