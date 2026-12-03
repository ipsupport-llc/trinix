# tests/agent/server.py OUTDIR - the host side of tests/agent/run.sh: a
# fake OpenAI chat endpoint on 127.0.0.1 (the guest reaches it as
# 10.0.2.2) with a scripted model. Each POST /v1/chat/completions is
# answered by the number of tool results in its messages: a write of
# hello.c (quotes, a tab, Cyrillic), an edit of it, a sh that builds and
# runs it, then a closing answer; the second answer goes chunked. The
# key "wrong" gets a 401. Each request's last message is appended to
# OUTDIR/log. It writes its port to OUTDIR/port and runs until killed.
import http.server, json, os, socketserver, sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
SRC = 'int main(void)\n{\n\tprintf("hello, world: привет\\n");\n\treturn 0;\n}\n'
STEPS = [
    ("write", {"path": "src/hello.c", "content": "#include <stdio.h>\n" + SRC}),
    ("edit", {"path": "src/hello.c", "old": "world", "new": "trinix"}),
    ("sh", {"command": "cc -o hello src/hello.c && ./hello"}),
]


def call(i, name, args):
    return {"id": "call_%d" % i, "type": "function", "function": {"name": name, "arguments": json.dumps(args, ensure_ascii=False)}}


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a): pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        msgs = body["messages"]
        with open(os.path.join(out, "log"), "a") as f:
            f.write(json.dumps(msgs[-1], ensure_ascii=False) + "\n")
        if self.path != "/v1/chat/completions":
            return self.send(404, {"error": {"message": "no such path " + self.path}})
        if self.headers.get("Authorization") == "Bearer wrong":
            return self.send(401, {"error": {"message": "Incorrect API key provided"}})
        n = sum(1 for m in msgs if m["role"] == "tool")
        if n < len(STEPS):
            msg = {"role": "assistant", "content": None, "tool_calls": [call(n, *STEPS[n])]}
        else:
            msg = {"role": "assistant", "content": "Готово: hello.c prints a greeting."}
        self.send(200, {"id": "x", "object": "chat.completion", "model": body["model"],
                        "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}],
                        "usage": {"prompt_tokens": 1, "completion_tokens": 1, "total_tokens": 2}}, n == 1)

    def send(self, code, obj, chunked=False):
        data = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Connection", "close")
        if chunked:
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(0, len(data), 50):
                part = data[i:i + 50]
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        self.close_connection = True


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


srv = S(("127.0.0.1", 0), H)
with open(os.path.join(out, "port"), "w") as f:
    f.write(str(srv.server_address[1]))
srv.serve_forever()
