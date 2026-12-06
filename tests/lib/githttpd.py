"""tests/lib/githttpd.py ROOT [PORT] - serve git repositories under ROOT
over the smart HTTP protocol, through the host's `git http-backend`
(CGI). The guest reaches it as 10.0.2.2. The port is printed on the
first line. Push needs the repositories marked receive.denyCurrentBranch
off or bare, and http-backend takes GIT_PROJECT_ROOT. The /v0 and /v2 URL
prefixes force the legacy response or require a v2 request, respectively."""
import http.server
import os
import subprocess
import sys
import urllib.parse

ROOT = os.path.abspath(sys.argv[1])
BACKEND = subprocess.run(["git", "--exec-path"], capture_output=True, text=True).stdout.strip() + "/git-http-backend"
if not os.path.exists(BACKEND):
    BACKEND = subprocess.run(["git", "--exec-path"], capture_output=True, text=True).stdout.strip() + "/git-http-backend"


class CGI(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def run_backend(self, body):
        env = dict(os.environ)
        env["GIT_PROJECT_ROOT"] = ROOT
        env["GIT_HTTP_EXPORT_ALL"] = "1"
        path = urllib.parse.unquote(self.path.split("?", 1)[0])
        env.pop("GIT_PROTOCOL", None)
        env.pop("HTTP_GIT_PROTOCOL", None)
        protocol = self.headers.get("Git-Protocol", "")
        if path.startswith("/v0/"):
            path = path[3:]
            protocol = ""
        elif path.startswith("/v2/"):
            if protocol != "version=2":
                self.send_error(400, "expected Git-Protocol: version=2")
                return
            path = path[3:]
        if protocol:
            env["GIT_PROTOCOL"] = protocol
        env["PATH_INFO"] = path
        env["REQUEST_METHOD"] = self.command
        env["QUERY_STRING"] = self.path.split("?", 1)[1] if "?" in self.path else ""
        env["CONTENT_TYPE"] = self.headers.get("Content-Type", "")
        env["HTTP_CONTENT_ENCODING"] = ""
        env["REMOTE_USER"] = ""
        env["REMOTE_ADDR"] = "127.0.0.1"
        env["GIT_COMMITTER_NAME"] = "test"
        env["GIT_COMMITTER_EMAIL"] = "test@host"
        r = subprocess.run([BACKEND], input=body, capture_output=True, env=env)
        head, _, payload = r.stdout.partition(b"\r\n\r\n")
        status = 200
        headers = []
        for line in head.split(b"\r\n"):
            k, _, v = line.partition(b": ")
            if k.lower() == b"status":
                status = int(v.split()[0])
            elif k:
                headers.append((k.decode(), v.decode()))
        self.send_response(status)
        for k, v in headers:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self):
        self.run_backend(None)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        self.run_backend(self.rfile.read(n))


def main():
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), CGI)
    print(srv.server_address[1], flush=True)
    srv.serve_forever()


main()
