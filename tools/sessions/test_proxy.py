#!/usr/bin/env python3
"""test_proxy.py - tools/sessions/proxy.py against a fake upstream, all on
127.0.0.1, no network. Run: python3 tools/sessions/test_proxy.py"""
import http.client, http.server, json, os, socketserver, subprocess, sys, tempfile, threading, time

KEY = "test-key-secret"
got = []


class Up(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        got.append((self.command, self.path, self.headers.get("Authorization"), None))
        data = json.dumps({"data": [{"id": "m1"}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        got.append((self.command, self.path, self.headers.get("Authorization"), body))
        data = json.dumps({"choices": [{"message": {"content": "hi " + self.path}}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def req(port, method, path, body=None, hdrs=None):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    c.request(method, path, body=body, headers=hdrs or {})
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, data


def main():
    fail = 0

    def check(name, cond):
        nonlocal fail
        print(("ok   " if cond else "FAIL ") + name)
        fail |= not cond

    up = S(("127.0.0.1", 0), Up)
    threading.Thread(target=up.serve_forever, daemon=True).start()
    uport = up.server_address[1]

    with tempfile.TemporaryDirectory() as tmp:
        env = dict(os.environ, OPENAI_API_KEY=KEY)
        p = subprocess.Popen([sys.executable, os.path.join(os.path.dirname(__file__), "proxy.py"),
                              "--upstream", "http://127.0.0.1:%d" % uport, "--dir", tmp],
                             env=env, stdout=subprocess.PIPE, text=True)
        try:
            port = int(p.stdout.readline())

            st, body = req(port, "POST", "/s/alpha/v1/chat/completions",
                           json.dumps({"model": "m", "messages": []}).encode(),
                           {"Content-Type": "application/json", "Authorization": "Bearer guest-key"})
            check("request forwarded, answer streamed back",
                  st == 200 and b"hi /v1/chat/completions" in body)
            check("the real key replaced the guest's", got[-1][2] == "Bearer " + KEY)
            check("the path kept after /s/alpha", got[-1][1] == "/v1/chat/completions")

            st, _ = req(port, "GET", "/s/alpha/v1/models")
            check("GET works too", st == 200)

            st, _ = req(port, "POST", "/v1/chat/completions", b"{}")
            check("a path without /s/ is refused", st == 404)
            st, _ = req(port, "POST", "/s/../v1/x", b"{}")
            check("a bad session name is refused", st == 404)

            try:
                st, _ = req(port, "POST", "/s/big/v1/x", b"x" * (8 * 1024 * 1024 + 1))
            except (ConnectionResetError, BrokenPipeError):
                st = 413            # refused before the body finished uploading
            check("an oversized request is refused", st == 413)

            time.sleep(0.3)
            log = open(os.path.join(tmp, "alpha.jsonl")).read()
            check("each exchange appended to sessions/alpha.jsonl, refused ones not",
                  log.count("\n") == 2)
            recs = [json.loads(x) for x in log.splitlines()]
            check("request and answer recorded", recs[0]["request"]["model"] == "m"
                  and recs[0]["status"] == 200 and recs[0]["answer"]["choices"])
            check("the key is never logged", KEY not in log and "guest-key" not in log)

            st, _ = req(port, "POST", "/s/beta/v1/chat/completions", b"{}")
            check("a second session gets its own file",
                  os.path.exists(os.path.join(tmp, "beta.jsonl")))
        finally:
            p.terminate()
            p.wait()
    up.shutdown()
    sys.exit(fail)


if __name__ == "__main__":
    main()
