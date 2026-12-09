#!/usr/bin/env python3
"""proxy.py - the logging endpoint between agent(1) in trinix and a real
OpenAI-compatible endpoint, for recording agent sessions (README.md).

    proxy.py --upstream https://api.openai.com --dir sessions --port 8321

The guest calls http://10.0.2.2:PORT/s/<session>/v1/... with any or no
key; the proxy replaces the Authorization header with the real one (the
host's OPENAI_API_KEY, or --keyfile: one line, mode 600), forwards the
request to UPSTREAM/<rest> over HTTPS, streams the answer back, and
appends {"ts", "request", "status", "answer"} to sessions/<session>.jsonl.
The key is never logged and never printed.

Bounds: a request body over 8 MiB is refused (413), the upstream has
300 s to answer (504), at most 16 requests are in flight (503). Only
paths of the shape /s/NAME/... are served; NAME is [A-Za-z0-9_-]{1,64}
and also names the log file, so it cannot escape --dir.
"""
import argparse, http.client, http.server, json, os, re, ssl, socketserver, sys, threading, time
import urllib.parse

MAXBODY = 8 * 1024 * 1024
TIMEOUT = 300
INFLIGHT = 16
SESS = re.compile(r"^/s/([A-Za-z0-9_-]{1,64})/(.+)$")

key = ""
lock = threading.Lock()
sema = threading.Semaphore(INFLIGHT)


def load(args):
    global key
    if args.keyfile:
        st = os.stat(args.keyfile)
        if st.st_mode & 0o77:
            sys.exit("proxy: %s is readable by others: chmod 600 it" % args.keyfile)
        key = open(args.keyfile).read().strip()
    else:
        key = os.environ.get("OPENAI_API_KEY", "").strip()
    if not key:
        sys.exit("proxy: no key: set OPENAI_API_KEY or pass --keyfile")


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def refuse(self, code, msg):
        print("proxy: %s %s -> %d %s" % (self.command, self.path, code, msg), file=sys.stderr)
        data = json.dumps({"error": {"message": msg}}).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        self.close_connection = True

    def do_GET(self):
        self.forward()

    def do_POST(self):
        self.forward()

    def forward(self):
        if not sema.acquire(blocking=False):
            return self.refuse(503, "proxy busy")
        try:
            self.handle_one()
        finally:
            sema.release()

    def handle_one(self):
        print("proxy: %s %s" % (self.command, self.path), file=sys.stderr)
        m = SESS.match(self.path)
        if not m:
            return self.refuse(404, "only /s/<session>/<path> is served")
        sess, rest = m.groups()
        n = int(self.headers.get("Content-Length") or 0)
        if n > MAXBODY:
            return self.refuse(413, "request too large")
        body = self.rfile.read(n) if n else None
        up = self.server.upstream
        conn = (http.client.HTTPSConnection(up.netloc, timeout=TIMEOUT, context=self.server.tls)
                if up.scheme == "https" else http.client.HTTPConnection(up.netloc, timeout=TIMEOUT))
        hdrs = {"Content-Type": self.headers.get("Content-Type", "application/json"),
                "Authorization": "Bearer " + key}
        path = up.path.rstrip("/") + "/" + rest
        try:
            conn.request(self.command, path, body=body, headers=hdrs)
            resp = conn.getresponse()
        except (OSError, http.client.HTTPException) as e:
            print("proxy: %s: %s" % (self.path, e), file=sys.stderr)
            return self.refuse(504, "the upstream did not answer")
        self.send_response(resp.status)
        self.send_header("Content-Type", resp.getheader("Content-Type") or "application/json")
        self.send_header("Connection", "close")
        self.end_headers()
        chunks = []
        while True:
            part = resp.read(65536)
            if not part:
                break
            chunks.append(part)
            self.wfile.write(part)
        conn.close()
        self.close_connection = True

        def decode(raw):
            if raw is None:
                return None
            try:
                return json.loads(raw)
            except (ValueError, UnicodeDecodeError):
                return raw.decode("utf-8", "replace")

        rec = {"ts": int(time.time()), "request": decode(body), "status": resp.status,
               "answer": decode(b"".join(chunks))}
        line = json.dumps(rec, ensure_ascii=False) + "\n"
        with lock:
            with open(os.path.join(self.server.dir, sess + ".jsonl"), "a") as f:
                f.write(line)


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--upstream", default="https://api.openai.com", help="the real endpoint's origin")
    p.add_argument("--dir", default="sessions", help="where the session JSONL logs go")
    p.add_argument("--port", type=int, default=0, help="127.0.0.1 port (0: a free one, printed)")
    p.add_argument("--keyfile", help="a 0600 file with the key instead of OPENAI_API_KEY")
    args = p.parse_args(argv)
    load(args)
    up = urllib.parse.urlparse(args.upstream)
    if up.scheme not in ("http", "https") or not up.netloc:
        p.error("--upstream must be an http(s) origin")
    os.makedirs(args.dir, exist_ok=True)
    srv = S(("127.0.0.1", args.port), H)
    srv.upstream, srv.dir = up, os.path.abspath(args.dir)
    srv.tls = ssl.create_default_context()
    print(srv.server_address[1], flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main(sys.argv[1:])
